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

std::string capture_shell(const std::string &cmd) {
  FILE *p = popen(cmd.c_str(), "r");
  if (!p) return "";
  char buf[512];
  std::string out;
  while (fgets(buf, sizeof(buf), p)) out += buf;
  pclose(p);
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
  std::string quoted = "'" + bin_path + "'";
  for (char c : bin_path) {
    if (c == '\'' || c == '\n' || c == '\r' || c == '\0') {
      std::cerr << "awl-abi: invalid character in binary path\n";
      return 1;
    }
  }
  std::string libs = capture_shell("/usr/bin/otool -L " + quoted + " 2>&1");
  if (libs.empty() || libs.find("is not an object file") != std::string::npos ||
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
  std::string build_ver = capture_shell(
      "/usr/bin/otool -l " + quoted + " 2>/dev/null | grep -A4 LC_BUILD_VERSION | head -n 5");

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
