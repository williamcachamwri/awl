#include <spawn.h>
#include <sys/wait.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

extern char **environ;

namespace fs = std::filesystem;

namespace {

int run_cmd(const std::vector<std::string> &args) {
  std::vector<char *> cargs;
  cargs.reserve(args.size() + 1);
  for (const auto &s : args) cargs.push_back(const_cast<char *>(s.c_str()));
  cargs.push_back(nullptr);
  pid_t pid = 0;
  int rc = posix_spawn(&pid, cargs[0], nullptr, nullptr, cargs.data(), environ);
  if (rc != 0) return -1;
  int status = 0;
  if (waitpid(pid, &status, 0) < 0) return -1;
  if (WIFEXITED(status)) return WEXITSTATUS(status);
  return -1;
}

std::string capture_cmd(const char *cmd) {
  FILE *p = popen(cmd, "r");
  if (!p) return "";
  char buf[512];
  std::string out;
  while (fgets(buf, sizeof(buf), p)) out += buf;
  pclose(p);
  while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
  return out;
}

std::string find_awlc(const char *argv0) {
  std::error_code ec;
  fs::path exe = fs::weakly_canonical(fs::path(argv0), ec);
  if (!ec) {
    fs::path sibling = exe.parent_path() / "awlc";
    if (fs::exists(sibling, ec)) return sibling.string();
    fs::path rel = exe.parent_path().parent_path().parent_path() /
                   "compiler" / "driver" / "awlc";
    if (fs::exists(rel, ec)) return rel.string();
  }
#ifdef AWL_DEFAULT_AWLC
  if (fs::exists(AWL_DEFAULT_AWLC, ec)) return AWL_DEFAULT_AWLC;
#endif
  return "";
}

std::string find_tool(const char *argv0, const char *tool_name,
                      const char *fallback_macro) {
  std::error_code ec;
  fs::path exe = fs::weakly_canonical(fs::path(argv0), ec);
  if (!ec) {
    fs::path sibling = exe.parent_path() / tool_name;
    if (fs::exists(sibling, ec)) return sibling.string();
    fs::path rel = exe.parent_path().parent_path() / tool_name / tool_name;
    if (fs::exists(rel, ec)) return rel.string();
  }
  if (fallback_macro && fs::exists(fallback_macro, ec)) return fallback_macro;
  return "";
}

void print_usage() {
  std::cout << "Usage: awl <command> [options]\n"
            << "Implemented commands:\n"
            << "  version                     Show toolchain version\n"
            << "  doctor                      Inspect compiler, LLVM, and Apple SDK health\n"
            << "  init <dir>                  Create a minimal Awl project\n"
            << "  check [file.awl]            Typecheck, ownership-check, and verify\n"
            << "  verify [file.awl]           Run formal verification and report obligations\n"
            << "  fmt [options] <file.awl>    Format Awl source canonically (via awl-fmt)\n"
            << "  abi [options]               Inspect ARM64 type layout or Mach-O linkage\n"
            << "  build [file.awl] ...        Compile native ARM64 Mach-O executable\n"
            << "  bundle <file.awl> --name N  Build signed macOS .app bundle\n"
            << "  run [file.awl] ...          Build and execute native ARM64 executable\n"
            << "  clean                       Remove build/ inside an Awl project\n";
}

int cmd_doctor(const std::string &awlc) {
  bool ok = true;
  std::cout << "Awl Toolchain Doctor\n";
  std::cout << "  awlc:       " << (awlc.empty() ? "MISSING" : awlc) << "\n";
  if (awlc.empty()) ok = false;
  std::string sdk = capture_cmd("xcrun --sdk macosx --show-sdk-path 2>/dev/null");
  std::cout << "  macOS SDK:  " << (sdk.empty() ? "MISSING" : sdk) << "\n";
  if (sdk.empty()) ok = false;
  std::string clang_v = capture_cmd("clang --version 2>/dev/null | head -n 1");
  std::cout << "  clang:      " << (clang_v.empty() ? "MISSING" : clang_v) << "\n";
  if (clang_v.empty()) ok = false;
  std::string lldb_p = capture_cmd("which lldb 2>/dev/null");
  std::cout << "  lldb:       " << (lldb_p.empty() ? "missing" : lldb_p) << "\n";
  std::cout << "  LLVM build: " << AWL_LLVM_VERSION << "\n";
  std::cout << "  status:     " << (ok ? "READY" : "BLOCKED") << "\n";
  return ok ? 0 : 1;
}

int cmd_init(const std::string &dir) {
  std::error_code ec;
  fs::path root(dir);
  if (fs::exists(root / "awl.toml", ec)) {
    std::cerr << "awl init: '" << dir << "/awl.toml' already exists\n";
    return 1;
  }
  fs::create_directories(root / "src", ec);
  if (ec) {
    std::cerr << "awl init: failed creating directory: " << ec.message() << "\n";
    return 1;
  }
  {
    std::ofstream mf(root / "awl.toml");
    mf << "[package]\nname = \"" << root.filename().string()
       << "\"\nversion = \"0.1.0\"\nentry = \"src/main.awl\"\n";
  }
  {
    std::ofstream sf(root / "src" / "main.awl");
    sf << "verified func add(a: UInt32, b: UInt32) -> UInt32\n"
       << "  requires a <= 1000\n"
       << "  requires b <= 1000\n"
       << "  ensures result == a + b\n"
       << "{\n"
       << "  return a + b\n"
       << "}\n\n"
       << "func main() -> Int32 {\n"
       << "  let sum = add(a: 20, b: 22)\n"
       << "  printInt(Int64(sum))\n"
       << "  return 0\n"
       << "}\n";
  }
  std::cout << "Initialized Awl project in " << root.string() << "\n";
  return 0;
}

struct AwlManifest {
  bool loaded = false;
  std::string name;
  std::string bundle_id;
  std::string entry;
  std::vector<std::string> sources;
  std::vector<std::string> frameworks;
  int opt_level = -1;
  int harden_level = 0;
  bool anti_debug = false;
};

std::string strip_toml_quotes(std::string s) {
  auto trim = [](std::string &x) {
    size_t b = 0;
    while (b < x.size() && (x[b] == ' ' || x[b] == '\t' || x[b] == '\r')) ++b;
    size_t e = x.size();
    while (e > b && (x[e - 1] == ' ' || x[e - 1] == '\t' || x[e - 1] == '\r')) --e;
    x = x.substr(b, e - b);
  };
  trim(s);
  if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
    return s.substr(1, s.size() - 2);
  }
  return s;
}

std::vector<std::string> parse_toml_string_array(const std::string &val) {
  std::vector<std::string> out;
  bool in_str = false;
  std::string cur;
  for (size_t i = 0; i < val.size(); ++i) {
    char c = val[i];
    if (c == '"') {
      if (in_str) {
        out.push_back(cur);
        cur.clear();
      }
      in_str = !in_str;
    } else if (in_str) {
      cur.push_back(c);
    }
  }
  return out;
}

AwlManifest load_manifest(const fs::path &path = "awl.toml") {
  AwlManifest m;
  std::ifstream in(path);
  if (!in.is_open()) return m;
  m.loaded = true;
  std::string line;
  while (std::getline(in, line)) {
    // Strip inline comments outside quotes.
    bool in_q = false;
    for (size_t i = 0; i < line.size(); ++i) {
      if (line[i] == '"') in_q = !in_q;
      else if (line[i] == '#' && !in_q) {
        line = line.substr(0, i);
        break;
      }
    }
    size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    std::string k = strip_toml_quotes(line.substr(0, eq));
    std::string v = strip_toml_quotes(line.substr(eq + 1));
    if (k == "name") m.name = v;
    else if (k == "bundle_id") m.bundle_id = v;
    else if (k == "entry") m.entry = v;
    else if (k == "sources") m.sources = parse_toml_string_array(line.substr(eq + 1));
    else if (k == "frameworks") m.frameworks = parse_toml_string_array(line.substr(eq + 1));
    else if (k == "opt_level") m.opt_level = std::atoi(v.c_str());
    else if (k == "harden" && v == "true") {
      if (m.harden_level < 2) m.harden_level = 2;
    } else if (k == "harden_level") {
      m.harden_level = std::atoi(v.c_str());
    } else if (k == "anti_debug" && v == "true") {
      m.anti_debug = true;
    }
  }
  return m;
}

std::string resolve_source(const std::string &explicit_src) {
  if (!explicit_src.empty()) return explicit_src;
  AwlManifest m = load_manifest();
  if (m.loaded) {
    if (!m.entry.empty() && fs::exists(m.entry)) return m.entry;
    if (!m.sources.empty() && fs::exists(m.sources[0])) return m.sources[0];
  }
  if (fs::exists("src/main.awl")) return "src/main.awl";
  return "";
}

}  // namespace

int main(int argc, char **argv) {
  if (argc < 2) {
    print_usage();
    return 1;
  }
  std::string cmd = argv[1];
  std::string awlc = find_awlc(argv[0]);

  if (cmd == "-h" || cmd == "--help" || cmd == "help") {
    print_usage();
    return 0;
  }
  if (cmd == "version" || cmd == "--version") {
    std::cout << "awl 0.1.0-alpha (LLVM " << AWL_LLVM_VERSION << ")\n";
    return 0;
  }
  if (cmd == "doctor") {
    return cmd_doctor(awlc);
  }
  if (cmd == "init") {
    if (argc < 3) {
      std::cerr << "awl init: missing directory argument\n";
      return 1;
    }
    return cmd_init(argv[2]);
  }
  if (cmd == "fmt") {
    std::string fmt = find_tool(argv[0], "awl-fmt", AWL_DEFAULT_AWL_FMT);
    if (fmt.empty()) {
      std::cerr << "awl fmt: cannot locate awl-fmt executable\n";
      return 1;
    }
    std::vector<std::string> args = {fmt};
    for (int i = 2; i < argc; ++i) args.emplace_back(argv[i]);
    return run_cmd(args);
  }
  if (cmd == "abi") {
    std::string abi = find_tool(argv[0], "awl-abi", AWL_DEFAULT_AWL_ABI);
    if (abi.empty()) {
      std::cerr << "awl abi: cannot locate awl-abi executable\n";
      return 1;
    }
    std::vector<std::string> args = {abi};
    for (int i = 2; i < argc; ++i) args.emplace_back(argv[i]);
    return run_cmd(args);
  }
  if (cmd == "clean") {
    if (!fs::exists("awl.toml")) {
      std::cerr << "awl clean: refusing to clean outside an Awl project (missing awl.toml)\n";
      return 1;
    }
    std::error_code ec;
    fs::remove_all("build", ec);
    if (ec) {
      std::cerr << "awl clean: " << ec.message() << "\n";
      return 1;
    }
    return 0;
  }

  if (awlc.empty()) {
    std::cerr << "awl: cannot locate awlc executable\n";
    return 1;
  }

  if (cmd == "check" || cmd == "verify") {
    std::string src = resolve_source(argc >= 3 ? argv[2] : "");
    if (src.empty()) {
      std::cerr << "awl " << cmd << ": no .awl file specified and src/main.awl not found\n";
      return 1;
    }
    return run_cmd({awlc, cmd == "verify" ? "--verify-only" : "--typecheck", src});
  }

  if (cmd == "bundle") {
    std::string src;
    std::string app_name = "AwlApp";
    std::string bundle_id;
    std::string out_app;
    std::vector<std::string> extra_flags;
    for (int i = 2; i < argc; ++i) {
      std::string a = argv[i];
      if (a == "--name" && i + 1 < argc) {
        app_name = argv[++i];
      } else if (a == "--id" && i + 1 < argc) {
        bundle_id = argv[++i];
      } else if (a == "-o" && i + 1 < argc) {
        out_app = argv[++i];
      } else if (!a.empty() && a[0] == '-') {
        extra_flags.push_back(a);
        if ((a == "-framework" || a == "--sdk" || a == "--target" ||
             a == "--runtime-lib" || a == "--harden-level" || a == "--harden-seed") &&
            i + 1 < argc) {
          extra_flags.push_back(argv[++i]);
        }
      } else if (src.empty()) {
        src = a;
      }
    }
    src = resolve_source(src);
    if (src.empty()) {
      std::cerr << "awl bundle: no .awl file specified and src/main.awl not found\n";
      return 1;
    }
    if (bundle_id.empty()) bundle_id = "org.awl-lang." + app_name;
    if (out_app.empty()) out_app = "build/" + app_name + ".app";
    fs::path app_root(out_app);
    fs::path contents = app_root / "Contents";
    fs::path macos_dir = contents / "MacOS";
    fs::path res_dir = contents / "Resources";
    std::error_code ec;
    fs::create_directories(macos_dir, ec);
    fs::create_directories(res_dir, ec);
    if (ec) {
      std::cerr << "awl bundle: failed creating bundle dirs: " << ec.message() << "\n";
      return 1;
    }
    fs::path exe_path = macos_dir / app_name;
    std::vector<std::string> build_cmd = {awlc, "-O2"};
    for (const auto &f : extra_flags) build_cmd.push_back(f);
    build_cmd.push_back(src);
    build_cmd.push_back("-o");
    build_cmd.push_back(exe_path.string());
    int brc = run_cmd(build_cmd);
    if (brc != 0) return brc;

    {
      std::ofstream pf(contents / "Info.plist", std::ios::binary | std::ios::trunc);
      pf << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
         << "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
         << "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
         << "<plist version=\"1.0\">\n"
         << "<dict>\n"
         << "  <key>CFBundleDevelopmentRegion</key>\n"
         << "  <string>en</string>\n"
         << "  <key>CFBundleExecutable</key>\n"
         << "  <string>" << app_name << "</string>\n"
         << "  <key>CFBundleIdentifier</key>\n"
         << "  <string>" << bundle_id << "</string>\n"
         << "  <key>CFBundleInfoDictionaryVersion</key>\n"
         << "  <string>6.0</string>\n"
         << "  <key>CFBundleName</key>\n"
         << "  <string>" << app_name << "</string>\n"
         << "  <key>CFBundlePackageType</key>\n"
         << "  <string>APPL</string>\n"
         << "  <key>CFBundleShortVersionString</key>\n"
         << "  <string>0.1.0</string>\n"
         << "  <key>CFBundleVersion</key>\n"
         << "  <string>1</string>\n"
         << "  <key>LSMinimumSystemVersion</key>\n"
         << "  <string>15.0</string>\n"
         << "  <key>NSHighResolutionCapable</key>\n"
         << "  <true/>\n"
         << "</dict>\n"
         << "</plist>\n";
    }
    int src_rc = run_cmd({"/usr/bin/codesign", "--force", "--sign", "-", app_root.string()});
    if (src_rc != 0) {
      std::cerr << "awl bundle: codesign failed with exit code " << src_rc << "\n";
      return 1;
    }
    std::cout << "Bundled and ad-hoc signed " << app_root.string() << "\n";
    return 0;
  }

  if (cmd == "build" || cmd == "run") {
    AwlManifest manifest = load_manifest();
    std::vector<std::string> srcs;
    std::string out_path;
    std::vector<std::string> extra_flags;
    bool cli_set_harden = false;
    bool cli_set_opt = false;
    for (int i = 2; i < argc; ++i) {
      std::string a = argv[i];
      if (a == "-o" && i + 1 < argc) {
        out_path = argv[++i];
      } else if (!a.empty() && a[0] == '-') {
        if (a.rfind("--harden", 0) == 0) cli_set_harden = true;
        if (a == "-O0" || a == "-O1" || a == "-O2" || a == "-O3") cli_set_opt = true;
        extra_flags.push_back(a);
        if ((a == "-framework" || a == "--sdk" || a == "--target" ||
             a == "--runtime-lib" || a == "--harden-level" || a == "--harden-seed") &&
            i + 1 < argc) {
          extra_flags.push_back(argv[++i]);
        }
      } else {
        srcs.push_back(a);
      }
    }
    if (srcs.empty()) {
      if (manifest.loaded && !manifest.sources.empty()) {
        srcs = manifest.sources;
      } else {
        std::string single = resolve_source("");
        if (!single.empty()) srcs.push_back(single);
      }
    }
    if (srcs.empty()) {
      std::cerr << "awl " << cmd << ": no .awl file specified and src/main.awl not found\n";
      return 1;
    }
    if (out_path.empty()) {
      std::error_code ec;
      fs::create_directories("build", ec);
      out_path = "build/" + (manifest.name.empty() ? std::string("app") : manifest.name);
    }
    std::vector<std::string> build_cmd = {awlc};
    if (manifest.loaded) {
      if (!cli_set_opt && manifest.opt_level >= 0) {
        build_cmd.push_back("-O" + std::to_string(manifest.opt_level));
      }
      if (!cli_set_harden && manifest.harden_level > 0) {
        build_cmd.push_back("--harden-level=" + std::to_string(manifest.harden_level));
      }
      if (!cli_set_harden && manifest.anti_debug) {
        build_cmd.push_back("--harden-anti-debug");
      }
      for (const auto &fw : manifest.frameworks) {
        build_cmd.push_back("-framework");
        build_cmd.push_back(fw);
      }
    }
    for (const auto &f : extra_flags) build_cmd.push_back(f);
    for (const auto &s : srcs) build_cmd.push_back(s);
    build_cmd.push_back("-o");
    build_cmd.push_back(out_path);

    int brc = run_cmd(build_cmd);
    if (brc != 0) return brc;
    if (cmd == "build") return 0;
    return run_cmd({out_path});
  }

  std::cerr << "awl: unknown command '" << cmd << "'\n";
  print_usage();
  return 1;
}
