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

void print_usage() {
  std::cout << "Usage: awl <command> [options]\n"
            << "Implemented commands:\n"
            << "  version                Show toolchain version\n"
            << "  doctor                 Inspect compiler, LLVM, and Apple SDK health\n"
            << "  init <dir>             Create a minimal Awl project\n"
            << "  check [file.awl]       Typecheck, ownership-check, and verify\n"
            << "  verify [file.awl]      Run formal verification and report obligations\n"
            << "  build [file.awl] ...   Compile native ARM64 Mach-O executable\n"
            << "  run [file.awl] ...     Build and execute native ARM64 executable\n"
            << "  clean                  Remove build/ inside an Awl project\n";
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

std::string resolve_source(const std::string &explicit_src) {
  if (!explicit_src.empty()) return explicit_src;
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

  if (cmd == "build" || cmd == "run") {
    std::string src;
    std::string out_path;
    std::vector<std::string> extra_flags;
    for (int i = 2; i < argc; ++i) {
      std::string a = argv[i];
      if (a == "-o" && i + 1 < argc) {
        out_path = argv[++i];
      } else if (!a.empty() && a[0] == '-') {
        extra_flags.push_back(a);
        if ((a == "-framework" || a == "--sdk" || a == "--target") && i + 1 < argc) {
          extra_flags.push_back(argv[++i]);
        }
      } else if (src.empty()) {
        src = a;
      }
    }
    src = resolve_source(src);
    if (src.empty()) {
      std::cerr << "awl " << cmd << ": no .awl file specified and src/main.awl not found\n";
      return 1;
    }
    if (out_path.empty()) {
      std::error_code ec;
      fs::create_directories("build", ec);
      out_path = "build/app";
    }
    std::vector<std::string> build_cmd = {awlc};
    for (const auto &f : extra_flags) build_cmd.push_back(f);
    build_cmd.push_back(src);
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
