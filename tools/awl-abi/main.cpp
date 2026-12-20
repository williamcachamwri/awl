#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "DiagnosticEngine.h"
#include "Lexer.h"
#include "Parser.h"
#include "Sema.h"
#include "SourceManager.h"
#include "TypeSystem.h"

extern char **environ;

namespace {

std::string json_escape(std::string_view s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (unsigned char c : s) {
    if (c == '"') out += "\\\"";
    else if (c == '\\') out += "\\\\";
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else if (c == '\t') out += "\\t";
    else out.push_back(static_cast<char>(c));
  }
  return out;
}

std::string capture_exec(const std::vector<std::string> &args, int *exit_code = nullptr) {
  int fds[2];
  if (pipe(fds) != 0) {
    if (exit_code) *exit_code = -1;
    return "";
  }
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_addclose(&actions, fds[0]);
  posix_spawn_file_actions_adddup2(&actions, fds[1], STDOUT_FILENO);
  posix_spawn_file_actions_adddup2(&actions, fds[1], STDERR_FILENO);
  posix_spawn_file_actions_addclose(&actions, fds[1]);

  std::vector<char *> argv;
  argv.reserve(args.size() + 1);
  for (const auto &s : args) argv.push_back(const_cast<char *>(s.c_str()));
  argv.push_back(nullptr);

  pid_t pid = 0;
  int rc = posix_spawn(&pid, argv[0], &actions, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  close(fds[1]);
  if (rc != 0) {
    close(fds[0]);
    if (exit_code) *exit_code = -1;
    return "";
  }
  std::string out;
  char buf[512];
  ssize_t n = 0;
  while ((n = read(fds[0], buf, sizeof(buf))) > 0) {
    out.append(buf, static_cast<size_t>(n));
  }
  close(fds[0]);
  int status = 0;
  if (waitpid(pid, &status, 0) >= 0 && WIFEXITED(status)) {
    if (exit_code) *exit_code = WEXITSTATUS(status);
  } else if (exit_code) {
    *exit_code = -1;
  }
  return out;
}

void print_usage(std::ostream &os) {
  os << "Usage:\n"
     << "  awl-abi --layout <file.awl> [--json]   Dump ARM64 type & export ABI layout\n"
     << "  awl-abi --inspect <macho-binary>       Verify Mach-O linkage and zero Swift runtime\n"
     << "  awl-abi --version                      Print tool version\n";
}

int cmd_layout(const std::string &path, bool json_mode) {
  awl::SourceManager sm;
  awl::LoadError lerr;
  auto fid = sm.load_file(path, &lerr);
  if (!fid.has_value()) {
    std::cerr << "awl-abi: " << lerr.message << "\n";
    return 1;
  }
  awl::StringInterner interner;
  awl::DiagnosticEngine diags;
  awl::Lexer lexer(sm, *fid, interner, diags);
  auto lex = lexer.lex_all();
  if (diags.has_errors()) {
    diags.print_all(sm, std::cerr);
    return 1;
  }
  awl::Parser parser(sm, *fid, std::move(lex), interner, diags);
  awl::ModuleAst ast = parser.parse_module();
  if (diags.has_errors()) {
    diags.print_all(sm, std::cerr);
    return 1;
  }
  awl::TypeRegistry types(interner);
  awl::Sema sema(ast, interner, types, diags);
  awl::SemaResult sres = sema.analyze();
  if (diags.has_errors()) {
    diags.print_all(sm, std::cerr);
    return 1;
  }

  if (json_mode) {
    std::cout << "{\n  \"abi\": \"awl-arm64-apple-v1\",\n  \"types\": [\n";
    bool first_t = true;
    for (awl::DeclId did : ast.top_level) {
      const awl::Decl &d = ast.decls[did];
      if (d.kind != awl::DeclKind::Struct && d.kind != awl::DeclKind::Class &&
          d.kind != awl::DeclKind::Enum) {
        continue;
      }
      if (!d.generic_params.empty()) continue;
      auto nit = sres.named_types.find(d.name);
      if (nit == sres.named_types.end()) continue;
      const awl::TypeInfo &ti = types.info(nit->second);
      if (!first_t) std::cout << ",\n";
      first_t = false;
      const char *kind_s = (d.kind == awl::DeclKind::Struct)  ? "struct"
                           : (d.kind == awl::DeclKind::Class) ? "class"
                                                              : "enum";
      std::cout << "    {\"name\": \"" << json_escape(types.format_type(nit->second))
                << "\", \"kind\": \"" << kind_s
                << "\", \"size\": " << ti.size
                << ", \"align\": " << ti.align;
      if (d.kind == awl::DeclKind::Class) {
        std::cout << ", \"instance_size\": " << ti.instance_size
                  << ", \"instance_align\": " << ti.instance_align
                  << ", \"objc\": " << (awl::has_flag(d.flags, awl::DeclFlags::ObjC) ? "true" : "false");
      }
      if (d.kind == awl::DeclKind::Enum) {
        std::cout << ", \"payload_size\": " << ti.enum_payload_size
                  << ", \"payload_align\": " << ti.enum_payload_align;
      }
      std::cout << ", \"fields\": [";
      for (size_t i = 0; i < ti.fields.size(); ++i) {
        if (i) std::cout << ", ";
        std::cout << "{\"name\": \"" << json_escape(interner.str(ti.fields[i].name))
                  << "\", \"type\": \"" << json_escape(types.format_type(ti.fields[i].type))
                  << "\", \"offset\": " << ti.fields[i].offset << "}";
      }
      std::cout << "]}";
    }
    std::cout << "\n  ],\n  \"exports\": [\n";
    bool first_f = true;
    for (awl::DeclId did : ast.top_level) {
      const awl::Decl &d = ast.decls[did];
      if (d.kind != awl::DeclKind::Func || !d.generic_params.empty()) continue;
      if (!awl::has_flag(d.flags, awl::DeclFlags::ExportC) && d.export_name.empty()) {
        continue;
      }
      auto fit = sres.func_sigs.find(did);
      if (fit == sres.func_sigs.end()) continue;
      if (!first_f) std::cout << ",\n";
      first_f = false;
      std::cout << "    {\"symbol\": \"" << json_escape(fit->second.link_name)
                << "\", \"return\": \"" << json_escape(types.format_type(fit->second.return_type))
                << "\", \"can_throw\": " << (fit->second.can_throw ? "true" : "false") << "}";
    }
    std::cout << "\n  ]\n}\n";
    return 0;
  }

  std::cout << "Awl ARM64 ABI Layout Report (" << path << ")\n";
  for (awl::DeclId did : ast.top_level) {
    const awl::Decl &d = ast.decls[did];
    if (d.kind != awl::DeclKind::Struct && d.kind != awl::DeclKind::Class &&
        d.kind != awl::DeclKind::Enum) {
      continue;
    }
    if (!d.generic_params.empty()) continue;
    auto nit = sres.named_types.find(d.name);
    if (nit == sres.named_types.end()) continue;
    const awl::TypeInfo &ti = types.info(nit->second);
    const char *kind_s = (d.kind == awl::DeclKind::Struct)  ? "struct"
                         : (d.kind == awl::DeclKind::Class) ? "class"
                                                            : "enum";
    std::cout << "  " << kind_s << " " << types.format_type(nit->second)
              << "  size=" << ti.size << " align=" << ti.align;
    if (d.kind == awl::DeclKind::Class) {
      std::cout << " instance_size=" << ti.instance_size
                << " instance_align=" << ti.instance_align;
    }
    if (d.kind == awl::DeclKind::Enum) {
      std::cout << " payload_size=" << ti.enum_payload_size
                << " payload_align=" << ti.enum_payload_align;
    }
    std::cout << "\n";
    for (const auto &f : ti.fields) {
      std::cout << "    +" << f.offset << "  " << interner.str(f.name) << ": "
                << types.format_type(f.type) << "\n";
    }
  }
  return 0;
}

int cmd_inspect(const std::string &bin_path) {
  int rc_libs = -1;
  std::string libs = capture_exec({"/usr/bin/otool", "-L", bin_path}, &rc_libs);
  if (rc_libs != 0 || libs.empty() ||
      libs.find("is not an object file") != std::string::npos ||
      libs.find("can't open file") != std::string::npos) {
    std::cerr << "awl-abi: cannot inspect Mach-O binary '" << bin_path << "'\n"
              << libs;
    return 1;
  }
  bool links_swift = false;
  std::string lower = libs;
  for (char &c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  if (lower.find("libswift") != std::string::npos ||
      lower.find("/swift") != std::string::npos) {
    links_swift = true;
  }
  int rc_lc = -1;
  std::string load_cmds = capture_exec({"/usr/bin/otool", "-l", bin_path}, &rc_lc);
  std::string build_ver;
  if (rc_lc == 0) {
    std::istringstream iss(load_cmds);
    std::string line;
    int capture_left = 0;
    while (std::getline(iss, line)) {
      if (line.find("LC_BUILD_VERSION") != std::string::npos) capture_left = 5;
      if (capture_left > 0) {
        build_ver += line + "\n";
        --capture_left;
        if (capture_left == 0) break;
      }
    }
  }

  std::cout << "Mach-O ABI Inspection: " << bin_path << "\n";
  if (!build_ver.empty()) {
    std::cout << build_ver;
  }
  std::cout << "Linked libraries:\n" << libs;
  std::cout << "Swift runtime linkage: " << (links_swift ? "DETECTED (FAIL)" : "NONE (OK)")
            << "\n";
  return links_swift ? 1 : 0;
}

}  // namespace

int main(int argc, char **argv) {
  std::string layout_path;
  std::string inspect_path;
  bool json_mode = false;

  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--layout" && i + 1 < argc) {
      layout_path = argv[++i];
    } else if (a == "--inspect" && i + 1 < argc) {
      inspect_path = argv[++i];
    } else if (a == "--json") {
      json_mode = true;
    } else if (a == "--version") {
      std::cout << "awl-abi 0.1.0-alpha\n";
      return 0;
    } else if (a == "-h" || a == "--help") {
      print_usage(std::cout);
      return 0;
    } else {
      std::cerr << "awl-abi: unknown option '" << a << "'\n";
      return 1;
    }
  }

  if (!layout_path.empty()) return cmd_layout(layout_path, json_mode);
  if (!inspect_path.empty()) return cmd_inspect(inspect_path);
  print_usage(std::cerr);
  return 1;
}
