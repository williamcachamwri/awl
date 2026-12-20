#include <pthread.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

#include "Ast.h"
#include "AwlIR.h"
#include "DiagnosticEngine.h"
#include "Lexer.h"
#include "LlvmCodegen.h"
#include "Optimizer.h"
#include "OwnershipChecker.h"
#include "Parser.h"
#include "SdkImporter.h"
#include "Sema.h"
#include "SourceManager.h"
#include "TypeSystem.h"
#include "Verifier.h"

extern char **environ;

namespace {

enum class OutputMode {
  Executable,
  EmitAst,
  EmitIr,
  EmitLlvm,
  EmitAssembly,
  EmitObject,
  TypecheckOnly,
  VerifyOnly,
};

struct CliOptions {
  std::vector<std::string> input_paths;
  std::string output_path;
  std::string sdk_path;
  std::string runtime_lib;
  std::string incremental_cache_dir;
  std::string inspect_sdk_framework;
  std::string target_triple = "arm64-apple-macosx15.0.0";
  std::vector<std::string> frameworks;
  std::vector<std::string> extra_objects;
  int opt_level = 0;
  int harden_level = 0;
  uint64_t harden_seed = 0;
  bool harden_anti_debug = false;
  unsigned jobs = 0;  // 0 = auto
  bool emit_debug_info = false;
  bool verify_sdk_imports = false;
  bool import_sdk_decls = false;
  bool link_objc = false;
  OutputMode mode = OutputMode::Executable;
  bool show_version = false;
  bool show_help = false;
};

void print_usage(std::ostream &os) {
  os << "Usage: awlc [options] <source.awl> [more.awl ...]\n"
     << "Options:\n"
     << "  --version                  Print compiler version\n"
     << "  -o <path>                  Output file path\n"
     << "  -g                         Emit DWARF debug info (and .dSYM for executables)\n"
     << "  -O0|-O1|-O2|-O3            Optimization level (default: -O0)\n"
     << "  -j <N>                     Parallel worker threads for multi-file builds\n"
     << "  --incremental-cache <dir>  Interface-hash incremental object cache directory\n"
     << "  --emit-ast                 Print parsed AST and exit\n"
     << "  --emit-ir                  Print verified Awl IR and exit\n"
     << "  --emit-llvm                Emit LLVM IR (.ll)\n"
     << "  --emit-assembly            Emit native assembly (.s)\n"
     << "  --emit-object              Emit native Mach-O object (.o)\n"
     << "  --typecheck                Run frontend and semantic checks only\n"
     << "  --verify-only              Run formal verification checks and report obligations\n"
     << "  --target <triple>          LLVM target triple (default: arm64-apple-macosx15.0.0)\n"
     << "  --sdk <path>               Apple SDK sysroot path\n"
     << "  --inspect-sdk <Framework>  Parse Apple SDK framework via libclang and print summary\n"
     << "  --verify-sdk-imports       Parse all imported Apple frameworks with libclang\n"
     << "  --import-sdk-decls         Inject referenced C/ObjC declarations from imported Apple SDKs\n"
     << "  --runtime-lib <path>       Path to libawl_runtime.a\n"
     << "  --objc                     Link Awl Objective-C runtime bridge and Foundation\n"
     << "  -framework <Name>          Link Apple framework\n"
     << "  --harden                   Enable binary hardening (level 2: string encryption, CFF, MBA, strip)\n"
     << "  --harden-level <0..3>      Hardening intensity (1=strings+MBA+symbols, 2=+CFF+opaque, 3=+decoys+anti-debug)\n"
     << "  --harden-seed <u64>        Deterministic seed for binary hardening transforms\n"
     << "  --harden-anti-debug        Inject public Darwin PT_DENY_ATTACH + sysctl P_TRACED guard\n"
     << "  -h, --help                 Show this help\n";
}

bool parse_args(int argc, char **argv, CliOptions &opts) {
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--version") {
      opts.show_version = true;
    } else if (a == "-h" || a == "--help") {
      opts.show_help = true;
    } else if (a == "--emit-ast") {
      opts.mode = OutputMode::EmitAst;
    } else if (a == "--emit-ir") {
      opts.mode = OutputMode::EmitIr;
    } else if (a == "--emit-llvm") {
      opts.mode = OutputMode::EmitLlvm;
    } else if (a == "--emit-assembly") {
      opts.mode = OutputMode::EmitAssembly;
    } else if (a == "--emit-object") {
      opts.mode = OutputMode::EmitObject;
    } else if (a == "--typecheck") {
      opts.mode = OutputMode::TypecheckOnly;
    } else if (a == "--verify-only") {
      opts.mode = OutputMode::VerifyOnly;
    } else if (a == "-g") {
      opts.emit_debug_info = true;
    } else if (a == "-O0") {
      opts.opt_level = 0;
    } else if (a == "-O1") {
      opts.opt_level = 1;
    } else if (a == "-O2" || a == "-O") {
      opts.opt_level = 2;
    } else if (a == "-O3") {
      opts.opt_level = 3;
    } else if (a == "-o" && i + 1 < argc) {
      opts.output_path = argv[++i];
    } else if (a == "-j" && i + 1 < argc) {
      int j = std::atoi(argv[++i]);
      opts.jobs = (j > 0) ? static_cast<unsigned>(j) : 1u;
    } else if (a == "--incremental-cache" && i + 1 < argc) {
      opts.incremental_cache_dir = argv[++i];
    } else if (a == "--sdk" && i + 1 < argc) {
      opts.sdk_path = argv[++i];
    } else if (a == "--inspect-sdk" && i + 1 < argc) {
      opts.inspect_sdk_framework = argv[++i];
    } else if (a == "--verify-sdk-imports") {
      opts.verify_sdk_imports = true;
    } else if (a == "--import-sdk-decls") {
      opts.import_sdk_decls = true;
    } else if (a == "--target" && i + 1 < argc) {
      opts.target_triple = argv[++i];
    } else if (a == "--runtime-lib" && i + 1 < argc) {
      opts.runtime_lib = argv[++i];
    } else if (a == "--objc") {
      opts.link_objc = true;
    } else if (a == "--harden") {
      if (opts.harden_level < 2) opts.harden_level = 2;
    } else if (a == "--harden-level" && i + 1 < argc) {
      opts.harden_level = std::atoi(argv[++i]);
    } else if (a.rfind("--harden-level=", 0) == 0) {
      opts.harden_level = std::atoi(a.c_str() + 15);
    } else if (a == "--harden-seed" && i + 1 < argc) {
      opts.harden_seed = std::strtoull(argv[++i], nullptr, 0);
    } else if (a.rfind("--harden-seed=", 0) == 0) {
      opts.harden_seed = std::strtoull(a.c_str() + 14, nullptr, 0);
    } else if (a == "--harden-anti-debug") {
      opts.harden_anti_debug = true;
      if (opts.harden_level == 0) opts.harden_level = 1;
    } else if (a == "-framework" && i + 1 < argc) {
      opts.frameworks.push_back(argv[++i]);
      opts.link_objc = true;
    } else if (a.size() > 2 && a.substr(a.size() - 2) == ".o") {
      opts.extra_objects.push_back(a);
    } else if (!a.empty() && a[0] == '-') {
      std::cerr << "awlc: unknown option '" << a << "'\n";
      return false;
    } else {
      opts.input_paths.push_back(a);
    }
  }
  return true;
}

// 128-bit dual-lane deterministic hash (FNV-1a + DJB2/SplitMix) for cache keys.
struct Hash128 {
  uint64_t h1 = 0xcbf29ce484222325ull;
  uint64_t h2 = 0x9e3779b97f4a7c15ull;

  void update(std::string_view s) {
    for (unsigned char c : s) {
      h1 ^= c;
      h1 *= 0x100000001b3ull;
      h2 = (h2 ^ (static_cast<uint64_t>(c) + 0x9e3779b97f4a7c15ull + (h2 << 6) + (h2 >> 2)));
    }
    h1 ^= 0xffull;
    h1 *= 0x100000001b3ull;
  }

  std::string hex() const {
    std::ostringstream oss;
    oss << std::hex << std::setfill('0') << std::setw(16) << h1
        << std::setw(16) << h2;
    return oss.str();
  }
};

void emit_type_ref_src(const awl::ModuleAst &m, const awl::StringInterner &in,
                       awl::TypeRefId id, std::ostream &os) {
  if (id == awl::kInvalidTypeRef || id >= m.types.size()) return;
  const awl::TypeRef &t = m.types[id];
  switch (t.kind) {
    case awl::TypeRefKind::Named:
      os << in.str(t.name);
      if (!t.args.empty()) {
        os << "<";
        for (size_t i = 0; i < t.args.size(); ++i) {
          if (i) os << ", ";
          emit_type_ref_src(m, in, t.args[i], os);
        }
        os << ">";
      }
      break;
    case awl::TypeRefKind::Optional:
      emit_type_ref_src(m, in, t.inner, os);
      os << "?";
      break;
    case awl::TypeRefKind::Array:
      os << "[";
      emit_type_ref_src(m, in, t.inner, os);
      os << "]";
      break;
    case awl::TypeRefKind::Tuple:
      os << "(";
      for (size_t i = 0; i < t.args.size(); ++i) {
        if (i) os << ", ";
        emit_type_ref_src(m, in, t.args[i], os);
      }
      os << ")";
      break;
    case awl::TypeRefKind::Function:
      os << "(";
      for (size_t i = 0; i < t.args.size(); ++i) {
        if (i) os << ", ";
        emit_type_ref_src(m, in, t.args[i], os);
      }
      os << ") -> ";
      emit_type_ref_src(m, in, t.ret, os);
      break;
  }
}

void emit_func_header_stub(const awl::ModuleAst &m, const awl::SourceManager &sm,
                           const awl::StringInterner &in, const awl::Decl &d,
                           std::ostream &os) {
  // Never export `main` across translation units.
  if (in.str(d.name) == "main" && !awl::has_flag(d.flags, awl::DeclFlags::Init) &&
      !awl::has_flag(d.flags, awl::DeclFlags::Deinit)) {
    return;
  }
  // Generic templates need their full body available for cross-file monomorphization.
  if (!d.generic_params.empty()) {
    os << sm.slice(d.span) << "\n";
    return;
  }
  if (awl::has_flag(d.flags, awl::DeclFlags::Deinit)) {
    return;  // Deinit is invoked solely via runtime descriptor in the defining TU.
  }
  if (awl::has_flag(d.flags, awl::DeclFlags::Private)) {
    return;  // Private top-level declarations stay local to their defining TU.
  }
  if (awl::has_flag(d.flags, awl::DeclFlags::Extern) &&
      !awl::has_flag(d.flags, awl::DeclFlags::Public)) {
    return;  // File-local extern FFI declarations stay local to their TU.
  }
  if (!d.export_name.empty()) {
    os << "@export(\"" << d.export_name << "\") ";
  } else if (awl::has_flag(d.flags, awl::DeclFlags::ExportC)) {
    os << "@export ";
  }
  if (awl::has_flag(d.flags, awl::DeclFlags::Extern)) {
    os << "extern ";
  } else {
    os << "@imported ";
  }
  if (awl::has_flag(d.flags, awl::DeclFlags::MainActor)) os << "@MainActor ";
  if (awl::has_flag(d.flags, awl::DeclFlags::Verified)) os << "verified ";
  if (awl::has_flag(d.flags, awl::DeclFlags::NoInline)) os << "@inline(never) ";
  if (awl::has_flag(d.flags, awl::DeclFlags::Async)) os << "async ";
  if (awl::has_flag(d.flags, awl::DeclFlags::Init)) {
    os << "init(";
  } else {
    os << "func " << in.str(d.name) << "(";
  }
  for (size_t i = 0; i < d.params.size(); ++i) {
    if (i) os << ", ";
    const auto &p = d.params[i];
    if (p.external_label != p.name) {
      os << in.str(p.external_label) << " ";
    }
    os << in.str(p.name) << ": ";
    if (p.ownership == awl::OwnershipMod::Borrow) os << "borrow ";
    else if (p.ownership == awl::OwnershipMod::Inout) os << "inout ";
    else if (p.ownership == awl::OwnershipMod::Move) os << "move ";
    emit_type_ref_src(m, in, p.type, os);
  }
  os << ")";
  if (d.can_throw) {
    os << " throws";
    if (d.error_type != awl::kInvalidTypeRef) {
      os << "(";
      emit_type_ref_src(m, in, d.error_type, os);
      os << ")";
    }
  }
  if (d.return_type != awl::kInvalidTypeRef) {
    os << " -> ";
    emit_type_ref_src(m, in, d.return_type, os);
  }
  os << ";\n";
}

// Emits canonical body-free Awl interface source for a parsed file.
// Function body edits produce the exact same interface string and hash.
std::string emit_interface_source(const awl::ModuleAst &m,
                                  const awl::SourceManager &sm,
                                  const awl::StringInterner &in) {
  std::ostringstream os;
  for (awl::DeclId did : m.top_level) {
    const awl::Decl &d = m.decls[did];
    if (d.kind == awl::DeclKind::Func) {
      emit_func_header_stub(m, sm, in, d, os);
    } else if (d.kind == awl::DeclKind::Struct || d.kind == awl::DeclKind::Class) {
      if (!d.generic_params.empty()) {
        os << sm.slice(d.span) << "\n";
        continue;
      }
      if (d.kind == awl::DeclKind::Class) os << "@imported ";
      if (awl::has_flag(d.flags, awl::DeclFlags::MainActor)) os << "@MainActor ";
      if (awl::has_flag(d.flags, awl::DeclFlags::ObjC)) os << "@objc ";
      if (awl::has_flag(d.flags, awl::DeclFlags::Noncopyable)) os << "noncopyable ";
      if (awl::has_flag(d.flags, awl::DeclFlags::Final)) os << "final ";
      os << (d.kind == awl::DeclKind::Struct ? "struct " : "class ")
         << in.str(d.name);
      if (!d.supertypes.empty()) {
        os << ": ";
        for (size_t i = 0; i < d.supertypes.size(); ++i) {
          if (i) os << ", ";
          emit_type_ref_src(m, in, d.supertypes[i], os);
        }
      }
      os << " {\n";
      for (awl::DeclId mid : d.members) {
        const awl::Decl &mem = m.decls[mid];
        if (mem.kind == awl::DeclKind::Field) {
          os << "  " << (mem.is_weak ? "weak " : "")
             << (mem.is_mutable ? "var " : "let ") << in.str(mem.name) << ": ";
          emit_type_ref_src(m, in, mem.field_type, os);
          if (mem.field_init != awl::kInvalidExpr) {
            os << " = " << sm.slice(m.exprs[mem.field_init].span);
          }
          os << "\n";
        } else if (mem.kind == awl::DeclKind::Func) {
          os << "  ";
          emit_func_header_stub(m, sm, in, mem, os);
        }
      }
      os << "}\n";
    } else if (d.kind == awl::DeclKind::Enum) {
      os << "enum " << in.str(d.name) << " {\n";
      for (const auto &ec : d.enum_cases) {
        os << "  case " << in.str(ec.name);
        if (!ec.payload_types.empty()) {
          os << "(";
          for (size_t i = 0; i < ec.payload_types.size(); ++i) {
            if (i) os << ", ";
            emit_type_ref_src(m, in, ec.payload_types[i], os);
          }
          os << ")";
        }
        os << "\n";
      }
      for (awl::DeclId mid : d.members) {
        if (m.decls[mid].kind == awl::DeclKind::Func) {
          os << "  ";
          emit_func_header_stub(m, sm, in, m.decls[mid], os);
        }
      }
      os << "}\n";
    } else if (d.kind == awl::DeclKind::Protocol) {
      os << sm.slice(d.span) << "\n";
    } else if (d.kind == awl::DeclKind::Extension) {
      os << "extension " << in.str(d.name);
      if (!d.supertypes.empty()) {
        os << ": ";
        for (size_t i = 0; i < d.supertypes.size(); ++i) {
          if (i) os << ", ";
          emit_type_ref_src(m, in, d.supertypes[i], os);
        }
      }
      os << " {\n";
      for (awl::DeclId mid : d.members) {
        if (m.decls[mid].kind == awl::DeclKind::Func) {
          os << "  ";
          emit_func_header_stub(m, sm, in, m.decls[mid], os);
        }
      }
      os << "}\n";
    } else if (d.kind == awl::DeclKind::TypeAlias) {
      os << "typealias " << in.str(d.name) << " = ";
      emit_type_ref_src(m, in, d.field_type, os);
      os << "\n";
    }
  }
  return os.str();
}

// Maps an LLVM Apple triple to the xcrun SDK name.
std::string sdk_name_for_triple(const std::string &triple) {
  if (triple.find("-ios") != std::string::npos) {
    return triple.find("simulator") != std::string::npos ? "iphonesimulator"
                                                          : "iphoneos";
  }
  return "macosx";
}

std::string discover_sdk(const std::string &triple) {
  std::string cmd = "xcrun --sdk " + sdk_name_for_triple(triple) +
                    " --show-sdk-path 2>/dev/null";
  FILE *pipe = popen(cmd.c_str(), "r");
  if (!pipe) return "";
  char buf[1024];
  std::string out;
  while (fgets(buf, sizeof(buf), pipe)) out += buf;
  pclose(pipe);
  while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
  return out;
}

std::string discover_runtime_lib(const char *argv0) {
  namespace fs = std::filesystem;
  std::error_code ec;
  fs::path exe = fs::weakly_canonical(fs::path(argv0), ec);
  if (!ec) {
    fs::path candidate = exe.parent_path().parent_path().parent_path() / "runtime" / "libawl_runtime.a";
    if (fs::exists(candidate, ec)) return candidate.string();
    fs::path sibling = exe.parent_path() / "libawl_runtime.a";
    if (fs::exists(sibling, ec)) return sibling.string();
  }
#ifdef AWL_DEFAULT_RUNTIME_LIB
  if (fs::exists(AWL_DEFAULT_RUNTIME_LIB, ec)) return AWL_DEFAULT_RUNTIME_LIB;
#endif
  return "";
}

int run_subprocess(const std::vector<std::string> &args) {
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

bool compile_buffer_to_object(const std::string &display_name,
                              const std::string &combined_source,
                              uint32_t debug_line_offset,
                              const CliOptions &opts,
                              const std::string &obj_path,
                              std::string &err_out) {
  awl::SourceManager sm;
  awl::LoadError lerr;
  auto fid = sm.add_buffer(display_name, combined_source, &lerr);
  if (!fid.has_value()) {
    err_out = "awlc: error: " + lerr.message + "\n";
    return false;
  }
  awl::StringInterner interner;
  awl::DiagnosticEngine diags;

  awl::Lexer lexer(sm, *fid, interner, diags);
  awl::LexResult lex = lexer.lex_all();
  if (diags.has_errors()) {
    err_out = diags.format_all(sm);
    return false;
  }
  awl::Parser parser(sm, *fid, std::move(lex), interner, diags);
  awl::ModuleAst ast = parser.parse_module();
  if (diags.has_errors()) {
    err_out = diags.format_all(sm);
    return false;
  }
  awl::TypeRegistry types(interner);
  awl::Sema sema(ast, interner, types, diags);
  awl::SemaResult sres = sema.analyze();
  if (diags.has_errors()) {
    err_out = diags.format_all(sm);
    return false;
  }
  if (!awl::check_ownership(ast, sres, interner, types, diags) || diags.has_errors()) {
    err_out = diags.format_all(sm);
    return false;
  }
  awl::VerificationReport vrep =
      awl::verify_module_contracts(ast, sres, interner, types, diags);
  if (!vrep.all_proved() || diags.has_errors()) {
    err_out = diags.format_all(sm);
    return false;
  }
  if (opts.mode == OutputMode::TypecheckOnly) return true;

  awl::IrModule ir = awl::lower_to_ir(ast, sres, interner, types, diags);
  if (!awl::verify_ir(ir, types, diags) || diags.has_errors()) {
    err_out = diags.format_all(sm);
    return false;
  }
  if (opts.opt_level > 0) {
    awl::optimize_ir(ir, types, diags);
    if (diags.has_errors()) {
      err_out = diags.format_all(sm);
      return false;
    }
  }
  awl::CodegenOptions cg_opts;
  cg_opts.target_triple = opts.target_triple;
  cg_opts.opt_level = opts.opt_level;
  cg_opts.emit = awl::EmitKind::Object;
  cg_opts.output_path = obj_path;
  cg_opts.emit_debug_info = opts.emit_debug_info && (opts.harden_level == 0);
  cg_opts.source_manager = &sm;
  cg_opts.debug_line_offset = debug_line_offset;
  cg_opts.harden.level = opts.harden_level;
  cg_opts.harden.anti_debug = opts.harden_anti_debug;
  cg_opts.harden.seed = opts.harden_seed;
  // Multi-file compilation preserves cross-TU symbols until final strip -x.
  cg_opts.harden.hide_internal_symbols = false;
  if (!awl::generate_code(ir, types, cg_opts, diags)) {
    err_out = diags.format_all(sm);
    return false;
  }
  return true;
}

bool process_ast_imports(const awl::ModuleAst &ast,
                         const awl::StringInterner &interner,
                         CliOptions &opts,
                         awl::DiagnosticEngine &diags,
                         std::string *synthesized_decls_out = nullptr) {
  std::string sdk = opts.sdk_path.empty() ? discover_sdk(opts.target_triple)
                                          : opts.sdk_path;
  std::unordered_set<std::string> referenced;
  std::unordered_set<std::string> already_declared;
  if (opts.import_sdk_decls && synthesized_decls_out) {
    for (const awl::Expr &e : ast.exprs) {
      if (e.ident != awl::kInvalidSymbolId) {
        referenced.insert(std::string(interner.str(e.ident)));
      }
    }
    for (const awl::TypeRef &tr : ast.types) {
      if (tr.name != awl::kInvalidSymbolId) {
        referenced.insert(std::string(interner.str(tr.name)));
      }
    }
    for (awl::DeclId did : ast.top_level) {
      const awl::Decl &d = ast.decls[did];
      if (d.name != awl::kInvalidSymbolId) {
        already_declared.insert(std::string(interner.str(d.name)));
      }
    }
  }
  for (awl::DeclId did : ast.top_level) {
    const awl::Decl &d = ast.decls[did];
    if (d.kind != awl::DeclKind::Import || d.module_path.empty()) continue;
    std::string fw(interner.str(d.module_path[0]));
    if (!awl::apple_framework_exists_in_sdk(sdk, fw)) {
      diags.error("F0001", d.span,
                  "Apple framework '" + fw + "' not found in active SDK '" + sdk + "'");
      return false;
    }
    opts.link_objc = true;
    if (std::find(opts.frameworks.begin(), opts.frameworks.end(), fw) ==
        opts.frameworks.end()) {
      opts.frameworks.push_back(fw);
    }
    if (opts.verify_sdk_imports || (opts.import_sdk_decls && synthesized_decls_out)) {
      awl::SdkImportResult r =
          awl::import_apple_framework(sdk, fw, opts.target_triple);
      if (!r.ok) {
        diags.error("F0002", d.span,
                    "failed importing Apple framework '" + fw + "': " + r.error);
        return false;
      }
      if (opts.import_sdk_decls && synthesized_decls_out) {
        std::string decls =
            awl::synthesize_awl_sdk_decls(r, referenced, already_declared);
        if (!decls.empty()) {
          *synthesized_decls_out += decls;
          for (const auto &fn : r.c_functions) {
            if (referenced.count(fn.name)) already_declared.insert(fn.name);
          }
          for (const auto &cls : r.objc_classes) {
            if (referenced.count(cls.name)) already_declared.insert(cls.name);
          }
        }
      }
    }
  }
  return true;
}

int link_objects(const CliOptions &opts, const char *argv0,
                 const std::vector<std::string> &objects,
                 const std::string &out_exe) {
  std::string sdk = opts.sdk_path.empty() ? discover_sdk(opts.target_triple) : opts.sdk_path;
  std::string rt = opts.runtime_lib.empty() ? discover_runtime_lib(argv0) : opts.runtime_lib;

  std::vector<std::string> link_cmd = {
      "/usr/bin/clang", "-target", opts.target_triple, "-Wl,-dead_strip",
  };
  if (opts.harden_level > 0 || opts.harden_anti_debug) {
    link_cmd.push_back("-Wl,-pie");
  }
  if (!sdk.empty()) {
    link_cmd.push_back("-isysroot");
    link_cmd.push_back(sdk);
  }
  for (const auto &obj : objects) link_cmd.push_back(obj);
  for (const auto &xo : opts.extra_objects) link_cmd.push_back(xo);
  if (!rt.empty()) link_cmd.push_back(rt);
  std::vector<std::string> fws;
  auto add_fw = [&](const std::string &fw) {
    if (std::find(fws.begin(), fws.end(), fw) == fws.end()) fws.push_back(fw);
  };
  if (opts.link_objc) {
#ifdef AWL_DEFAULT_OBJC_RUNTIME_LIB
    std::error_code ec_o;
    if (std::filesystem::exists(AWL_DEFAULT_OBJC_RUNTIME_LIB, ec_o)) {
      link_cmd.push_back(AWL_DEFAULT_OBJC_RUNTIME_LIB);
    }
#endif
    link_cmd.push_back("-lobjc");
    add_fw("Foundation");
    if (sdk_name_for_triple(opts.target_triple) == "macosx") {
      add_fw("AppKit");
    }
  }
  for (const auto &fw : opts.frameworks) add_fw(fw);
  for (const auto &fw : fws) {
    link_cmd.push_back("-framework");
    link_cmd.push_back(fw);
  }
  link_cmd.push_back("-o");
  link_cmd.push_back(out_exe);
  int lrc = run_subprocess(link_cmd);
  if (lrc == 0 && (opts.harden_level > 0 || opts.harden_anti_debug)) {
    // Strip all local/internal Mach-O symbols while preserving dyld imports,
    // @objc metadata, and exported entry points (safe for codesign & AppKit).
    (void)run_subprocess({"/usr/bin/strip", "-x", out_exe});
  }
  return lrc;
}

int run_multifile_build(CliOptions opts, const char *argv0) {
  namespace fs = std::filesystem;
  const size_t n = opts.input_paths.size();

  struct FileUnit {
    std::string path;
    std::string content;
    std::string iface_src;
    std::string content_hash;
    std::string iface_hash;
    std::string obj_path;
    bool cache_hit = false;
  };
  std::vector<FileUnit> units(n);

  // Stage 1: Load, parse, and extract body-insensitive canonical interfaces.
  for (size_t i = 0; i < n; ++i) {
    units[i].path = opts.input_paths[i];
    awl::SourceManager sm;
    awl::LoadError lerr;
    auto fid = sm.load_file(units[i].path, &lerr);
    if (!fid.has_value()) {
      std::cerr << "awlc: error: " << lerr.message << "\n";
      return 1;
    }
    units[i].content = sm.get_file(*fid)->content;
    awl::StringInterner interner;
    awl::DiagnosticEngine diags;
    awl::Lexer lex(sm, *fid, interner, diags);
    awl::LexResult lr = lex.lex_all();
    if (diags.has_errors()) {
      diags.print_all(sm, std::cerr);
      return 1;
    }
    awl::Parser parser(sm, *fid, std::move(lr), interner, diags);
    awl::ModuleAst ast = parser.parse_module();
    if (diags.has_errors()) {
      diags.print_all(sm, std::cerr);
      return 1;
    }
    if (!process_ast_imports(ast, interner, opts, diags)) {
      diags.print_all(sm, std::cerr);
      return 1;
    }
    units[i].iface_src = emit_interface_source(ast, sm, interner);

    Hash128 ch;
    ch.update(units[i].content);
    units[i].content_hash = ch.hex();

    Hash128 ih;
    ih.update(units[i].iface_src);
    units[i].iface_hash = ih.hex();
  }

  // Compute combined module interface fingerprint (insensitive to function bodies).
  Hash128 mod_ih;
  mod_ih.update("awlc-0.1.0");
  mod_ih.update(opts.target_triple);
  mod_ih.update(std::to_string(opts.opt_level));
  mod_ih.update(opts.emit_debug_info ? "g1" : "g0");
  mod_ih.update("h" + std::to_string(opts.harden_level) +
                (opts.harden_anti_debug ? "d1" : "d0") +
                std::to_string(opts.harden_seed));
  for (const auto &u : units) {
    mod_ih.update(u.iface_hash);
  }
  std::string mod_iface_hex = mod_ih.hex();

  bool use_cache = !opts.incremental_cache_dir.empty() &&
                   opts.mode != OutputMode::TypecheckOnly;
  std::vector<std::string> temp_objects_to_remove;
  if (use_cache) {
    std::error_code ec;
    fs::create_directories(opts.incremental_cache_dir, ec);
    if (ec) {
      std::cerr << "awlc: cannot create cache dir: " << ec.message() << "\n";
      return 1;
    }
  }

  std::vector<size_t> misses;
  for (size_t i = 0; i < n; ++i) {
    if (use_cache) {
      Hash128 fk;
      fk.update(units[i].content_hash);
      fk.update(mod_iface_hex);
      std::string stem = fs::path(units[i].path).stem().string();
      fs::path cached = fs::path(opts.incremental_cache_dir) /
                        (stem + "_" + fk.hex() + ".o");
      units[i].obj_path = cached.string();
      std::error_code ec;
      if (fs::exists(cached, ec) && fs::file_size(cached, ec) > 0) {
        units[i].cache_hit = true;
      } else {
        misses.push_back(i);
      }
    } else {
      std::string tmp_obj =
          (opts.output_path.empty() ? "a.out" : opts.output_path) +
          ".awl_tu" + std::to_string(i) + "_" + std::to_string(getpid()) + ".o";
      units[i].obj_path = tmp_obj;
      if (opts.mode != OutputMode::TypecheckOnly) {
        temp_objects_to_remove.push_back(tmp_obj);
      }
      misses.push_back(i);
    }
  }

  // Stage 2: Compile only cache-miss TUs in parallel across worker threads.
  std::atomic<bool> failed{false};
  std::atomic<size_t> next_miss{0};
  std::mutex err_mu;
  std::string first_err;

  auto compile_one = [&](size_t idx) {
    std::string combined;
    combined.reserve(units[idx].content.size() + 4096);
    uint32_t prefix_lines = 0;
    for (size_t j = 0; j < n; ++j) {
      if (j != idx && !units[j].iface_src.empty()) {
        for (char ch : units[j].iface_src) {
          if (ch == '\n') ++prefix_lines;
        }
        combined += units[j].iface_src;
        combined.push_back('\n');
        ++prefix_lines;
      }
    }
    combined += units[idx].content;

    std::string target_obj = units[idx].obj_path;
    std::string tmp_write =
        use_cache ? (target_obj + ".tmp." + std::to_string(getpid())) : target_obj;
    std::string err;
    if (!compile_buffer_to_object(units[idx].path, combined, prefix_lines, opts,
                                  tmp_write, err)) {
      std::lock_guard<std::mutex> lk(err_mu);
      if (first_err.empty()) first_err = std::move(err);
      failed.store(true);
      std::error_code ec;
      if (use_cache) fs::remove(tmp_write, ec);
      return;
    }
    if (use_cache) {
      std::error_code ec;
      fs::rename(tmp_write, target_obj, ec);
      if (ec) {
        std::lock_guard<std::mutex> lk(err_mu);
        if (first_err.empty()) {
          first_err = "awlc: failed to commit cache object: " + ec.message() + "\n";
        }
        failed.store(true);
      }
    }
  };

  if (!misses.empty()) {
    unsigned hw = std::thread::hardware_concurrency();
    unsigned num_threads = opts.jobs > 0 ? opts.jobs : (hw > 0 ? hw : 4u);
    num_threads = static_cast<unsigned>(
        std::min<size_t>(misses.size(), std::max(1u, num_threads)));
    if (num_threads <= 1) {
      for (size_t idx : misses) {
        compile_one(idx);
        if (failed.load()) break;
      }
    } else {
      struct WorkerCtx {
        const std::vector<size_t> *misses;
        std::atomic<size_t> *next_miss;
        std::atomic<bool> *failed;
        decltype(&compile_one) compile_fn;
      };
      WorkerCtx ctx{&misses, &next_miss, &failed, &compile_one};
      auto worker_entry = [](void *arg) -> void * {
        auto *c = static_cast<WorkerCtx *>(arg);
        while (!c->failed->load()) {
          size_t k = c->next_miss->fetch_add(1);
          if (k >= c->misses->size()) break;
          (*c->compile_fn)((*c->misses)[k]);
        }
        return nullptr;
      };
      pthread_attr_t attr;
      pthread_attr_init(&attr);
      // Match main-thread 8 MiB stack so parallel builds match single-thread depth limits.
      pthread_attr_setstacksize(&attr, 8u * 1024u * 1024u);
      std::vector<pthread_t> workers(num_threads);
      unsigned created = 0;
      for (unsigned t = 0; t < num_threads; ++t) {
        if (pthread_create(&workers[t], &attr, worker_entry, &ctx) == 0) {
          ++created;
        } else {
          worker_entry(&ctx);
        }
      }
      pthread_attr_destroy(&attr);
      for (unsigned t = 0; t < created; ++t) {
        pthread_join(workers[t], nullptr);
      }
    }
  }

  if (failed.load()) {
    for (const auto &p : temp_objects_to_remove) {
      std::error_code ec;
      fs::remove(p, ec);
    }
    std::cerr << first_err;
    return 1;
  }

  if (opts.mode == OutputMode::TypecheckOnly) return 0;

  std::vector<std::string> objects;
  objects.reserve(n);
  for (const auto &u : units) objects.push_back(u.obj_path);

  std::string out_exe = opts.output_path.empty() ? "a.out" : opts.output_path;
  int link_rc = link_objects(opts, argv0, objects, out_exe);
  if (link_rc == 0 && opts.emit_debug_info) {
    (void)run_subprocess({"/usr/bin/dsymutil", out_exe, "-o", out_exe + ".dSYM"});
  }
  for (const auto &p : temp_objects_to_remove) {
    std::error_code ec;
    fs::remove(p, ec);
  }
  if (link_rc != 0) {
    std::cerr << "awlc: linker failed with exit code " << link_rc << "\n";
    return 1;
  }
  return 0;
}

}  // namespace

int main(int argc, char **argv) {
  CliOptions opts;
  if (!parse_args(argc, argv, opts)) return 1;
  if (opts.show_help) {
    print_usage(std::cout);
    return 0;
  }
  if (opts.show_version) {
    std::cout << "awlc 0.1.0-alpha (LLVM " << AWL_LLVM_VERSION << ", target "
              << opts.target_triple << ")\n";
    return 0;
  }
  if (!opts.inspect_sdk_framework.empty()) {
    std::string sdk = opts.sdk_path.empty() ? discover_sdk(opts.target_triple)
                                            : opts.sdk_path;
    awl::SdkImportResult r = awl::import_apple_framework(
        sdk, opts.inspect_sdk_framework, opts.target_triple);
    if (!r.ok) {
      std::cerr << "awlc: --inspect-sdk failed: " << r.error << "\n";
      return 1;
    }
    std::cout << "framework: " << opts.inspect_sdk_framework << "\n"
              << "sdk: " << sdk << "\n"
              << "objc_classes: " << r.objc_classes.size() << "\n"
              << "c_functions: " << r.c_functions.size() << "\n";
    for (size_t i = 0; i < r.objc_classes.size() && i < 8; ++i) {
      std::cout << "  class " << r.objc_classes[i].name;
      if (!r.objc_classes[i].superclass.empty()) {
        std::cout << " : " << r.objc_classes[i].superclass;
      }
      std::cout << " (" << r.objc_classes[i].methods.size() << " members)\n";
    }
    return 0;
  }
  if (opts.input_paths.empty()) {
    std::cerr << "awlc: no input file\n";
    print_usage(std::cerr);
    return 1;
  }

  if (opts.input_paths.size() > 1) {
    return run_multifile_build(opts, argv[0]);
  }

  const std::string &input_path = opts.input_paths[0];
  awl::SourceManager sm;
  awl::LoadError load_err;
  auto fid = sm.load_file(input_path, &load_err);
  if (!fid.has_value()) {
    std::cerr << "awlc: error: " << load_err.message << "\n";
    return 1;
  }

  awl::StringInterner interner;
  awl::DiagnosticEngine diags;

  awl::Lexer lexer(sm, *fid, interner, diags);
  awl::LexResult lex = lexer.lex_all();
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
  std::string sdk_prelude;
  if (!process_ast_imports(ast, interner, opts, diags, &sdk_prelude)) {
    diags.print_all(sm, std::cerr);
    return 1;
  }

  uint32_t single_debug_line_offset = 0;
  awl::SourceManager combined_sm;
  awl::SourceManager *active_sm = &sm;
  if (!sdk_prelude.empty()) {
    for (char c : sdk_prelude) {
      if (c == '\n') ++single_debug_line_offset;
    }
    std::string merged = sdk_prelude + sm.get_file(*fid)->content;
    awl::LoadError merr;
    auto mfid = combined_sm.add_buffer(input_path, std::move(merged), &merr);
    if (!mfid.has_value()) {
      std::cerr << "awlc: error: " << merr.message << "\n";
      return 1;
    }
    active_sm = &combined_sm;
    awl::Lexer mlex(combined_sm, *mfid, interner, diags);
    awl::LexResult mlr = mlex.lex_all();
    if (diags.has_errors()) {
      diags.print_all(combined_sm, std::cerr);
      return 1;
    }
    awl::Parser mparser(combined_sm, *mfid, std::move(mlr), interner, diags);
    ast = mparser.parse_module();
    if (diags.has_errors()) {
      diags.print_all(combined_sm, std::cerr);
      return 1;
    }
  }

  if (opts.mode == OutputMode::EmitAst) {
    awl::print_ast(ast, interner, std::cout);
    return 0;
  }

  awl::TypeRegistry types(interner);
  awl::Sema sema(ast, interner, types, diags);
  awl::SemaResult sres = sema.analyze();
  if (diags.has_errors()) {
    diags.print_all(*active_sm, std::cerr);
    return 1;
  }

  if (!awl::check_ownership(ast, sres, interner, types, diags) ||
      diags.has_errors()) {
    diags.print_all(*active_sm, std::cerr);
    return 1;
  }

  awl::VerificationReport vrep =
      awl::verify_module_contracts(ast, sres, interner, types, diags);
  if (!vrep.all_proved() || diags.has_errors()) {
    diags.print_all(*active_sm, std::cerr);
    return 1;
  }

  if (opts.mode == OutputMode::VerifyOnly) {
    std::cout << "verified " << vrep.functions_checked << " function(s): "
              << vrep.obligations_proved << "/" << vrep.obligations_total
              << " obligation(s) proved, " << vrep.axioms.size()
              << " explicit unsafe axiom(s)\n"
              << "boundary: source/IR contracts checked; LLVM backend and foreign calls are unverified\n";
    return 0;
  }

  if (opts.mode == OutputMode::TypecheckOnly) {
    return 0;
  }

  awl::IrModule ir = awl::lower_to_ir(ast, sres, interner, types, diags);
  if (!awl::verify_ir(ir, types, diags) || diags.has_errors()) {
    diags.print_all(sm, std::cerr);
    return 1;
  }

  if (opts.opt_level > 0) {
    awl::optimize_ir(ir, types, diags);
    if (diags.has_errors()) {
      diags.print_all(sm, std::cerr);
      return 1;
    }
  }

  if (opts.mode == OutputMode::EmitIr) {
    awl::print_ir(ir, types, std::cout);
    return 0;
  }

  awl::CodegenOptions cg_opts;
  cg_opts.target_triple = opts.target_triple;
  cg_opts.opt_level = opts.opt_level;
  cg_opts.emit_debug_info = opts.emit_debug_info && (opts.harden_level == 0);
  cg_opts.source_manager = active_sm;
  cg_opts.debug_line_offset = single_debug_line_offset;
  cg_opts.harden.level = opts.harden_level;
  cg_opts.harden.anti_debug = opts.harden_anti_debug;
  cg_opts.harden.seed = opts.harden_seed;
  cg_opts.harden.hide_internal_symbols =
      (opts.mode == OutputMode::Executable || opts.mode == OutputMode::EmitLlvm ||
       opts.mode == OutputMode::EmitAssembly);

  if (opts.mode == OutputMode::EmitLlvm) {
    cg_opts.emit = awl::EmitKind::LlvmIr;
    cg_opts.output_path = opts.output_path.empty() ? "-" : opts.output_path;
    std::string text;
    if (!awl::generate_code(ir, types, cg_opts, diags, &text)) {
      diags.print_all(sm, std::cerr);
      return 1;
    }
    if (cg_opts.output_path == "-") std::cout << text;
    return 0;
  }

  if (opts.mode == OutputMode::EmitAssembly) {
    cg_opts.emit = awl::EmitKind::Assembly;
    cg_opts.output_path = opts.output_path.empty() ? "-" : opts.output_path;
    std::string text;
    if (!awl::generate_code(ir, types, cg_opts, diags, &text)) {
      diags.print_all(sm, std::cerr);
      return 1;
    }
    if (cg_opts.output_path == "-") std::cout << text;
    return 0;
  }

  if (opts.mode == OutputMode::EmitObject) {
    cg_opts.emit = awl::EmitKind::Object;
    cg_opts.output_path = opts.output_path.empty() ? "a.o" : opts.output_path;
    if (!awl::generate_code(ir, types, cg_opts, diags)) {
      diags.print_all(sm, std::cerr);
      return 1;
    }
    return 0;
  }

  std::string out_exe = opts.output_path.empty() ? "a.out" : opts.output_path;
  std::string tmp_obj = out_exe + ".awl_tmp_" + std::to_string(getpid()) + ".o";
  cg_opts.emit = awl::EmitKind::Object;
  cg_opts.output_path = tmp_obj;
  if (!awl::generate_code(ir, types, cg_opts, diags)) {
    diags.print_all(sm, std::cerr);
    return 1;
  }

  int link_rc = link_objects(opts, argv[0], {tmp_obj}, out_exe);
  if (link_rc == 0 && opts.emit_debug_info) {
    (void)run_subprocess({"/usr/bin/dsymutil", out_exe, "-o", out_exe + ".dSYM"});
  }
  std::error_code rm_ec;
  std::filesystem::remove(tmp_obj, rm_ec);
  if (link_rc != 0) {
    std::cerr << "awlc: linker failed with exit code " << link_rc << "\n";
    return 1;
  }
  return 0;
}
