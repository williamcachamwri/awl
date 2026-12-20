#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "Ast.h"
#include "AwlIR.h"
#include "DiagnosticEngine.h"
#include "Lexer.h"
#include "LlvmCodegen.h"
#include "Optimizer.h"
#include "OwnershipChecker.h"
#include "Parser.h"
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
  std::string input_path;
  std::string output_path;
  std::string sdk_path;
  std::string runtime_lib;
  std::string target_triple = "arm64-apple-macosx15.0.0";
  std::vector<std::string> frameworks;
  std::vector<std::string> extra_objects;
  int opt_level = 0;
  bool link_objc = false;
  OutputMode mode = OutputMode::Executable;
  bool show_version = false;
  bool show_help = false;
};

void print_usage(std::ostream &os) {
  os << "Usage: awlc [options] <source.awl>\n"
     << "Options:\n"
     << "  --version            Print compiler version\n"
     << "  -o <path>            Output file path\n"
     << "  -O0|-O1|-O2|-O3      Optimization level (default: -O0)\n"
     << "  --emit-ast           Print parsed AST and exit\n"
     << "  --emit-ir            Print verified Awl IR and exit\n"
     << "  --emit-llvm          Emit LLVM IR (.ll)\n"
     << "  --emit-assembly      Emit native assembly (.s)\n"
     << "  --emit-object        Emit native Mach-O object (.o)\n"
     << "  --typecheck          Run frontend and semantic checks only\n"
     << "  --verify-only        Run formal verification checks and report obligations\n"
     << "  --target <triple>    LLVM target triple (default: arm64-apple-macosx15.0.0)\n"
     << "  --sdk <path>         Apple SDK sysroot path\n"
     << "  --runtime-lib <path> Path to libawl_runtime.a\n"
     << "  --objc               Link Awl Objective-C runtime bridge and Foundation\n"
     << "  -framework <Name>    Link Apple framework\n"
     << "  -h, --help           Show this help\n";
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
    } else if (a == "--sdk" && i + 1 < argc) {
      opts.sdk_path = argv[++i];
    } else if (a == "--target" && i + 1 < argc) {
      opts.target_triple = argv[++i];
    } else if (a == "--runtime-lib" && i + 1 < argc) {
      opts.runtime_lib = argv[++i];
    } else if (a == "--objc") {
      opts.link_objc = true;
    } else if (a == "-framework" && i + 1 < argc) {
      opts.frameworks.push_back(argv[++i]);
      opts.link_objc = true;
    } else if (a.size() > 2 && a.substr(a.size() - 2) == ".o") {
      opts.extra_objects.push_back(a);
    } else if (!a.empty() && a[0] == '-') {
      std::cerr << "awlc: unknown option '" << a << "'\n";
      return false;
    } else if (opts.input_path.empty()) {
      opts.input_path = a;
    } else {
      std::cerr << "awlc: multiple input files not yet supported: '" << a << "'\n";
      return false;
    }
  }
  return true;
}

std::string discover_macos_sdk() {
  FILE *pipe = popen("xcrun --sdk macosx --show-sdk-path 2>/dev/null", "r");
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
    // Check build/<preset>/runtime/libawl_runtime.a relative to compiler/driver/awlc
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
  if (opts.input_path.empty()) {
    std::cerr << "awlc: no input file\n";
    print_usage(std::cerr);
    return 1;
  }

  awl::SourceManager sm;
  awl::LoadError load_err;
  auto fid = sm.load_file(opts.input_path, &load_err);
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

  if (opts.mode == OutputMode::EmitAst) {
    awl::print_ast(ast, interner, std::cout);
    return 0;
  }

  awl::TypeRegistry types(interner);
  awl::Sema sema(ast, interner, types, diags);
  awl::SemaResult sres = sema.analyze();
  if (diags.has_errors()) {
    diags.print_all(sm, std::cerr);
    return 1;
  }

  if (!awl::check_ownership(ast, sres, interner, types, diags) ||
      diags.has_errors()) {
    diags.print_all(sm, std::cerr);
    return 1;
  }

  awl::VerificationReport vrep =
      awl::verify_module_contracts(ast, sres, interner, types, diags);
  if (!vrep.all_proved() || diags.has_errors()) {
    diags.print_all(sm, std::cerr);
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

  // Executable mode: emit native Mach-O .o then link against libawl_runtime.a
  std::string out_exe = opts.output_path.empty() ? "a.out" : opts.output_path;
  std::string tmp_obj = out_exe + ".awl_tmp_" + std::to_string(getpid()) + ".o";
  cg_opts.emit = awl::EmitKind::Object;
  cg_opts.output_path = tmp_obj;
  if (!awl::generate_code(ir, types, cg_opts, diags)) {
    diags.print_all(sm, std::cerr);
    return 1;
  }

  std::string sdk = opts.sdk_path.empty() ? discover_macos_sdk() : opts.sdk_path;
  std::string rt = opts.runtime_lib.empty() ? discover_runtime_lib(argv[0]) : opts.runtime_lib;

  std::vector<std::string> link_cmd = {
      "/usr/bin/clang", "-arch", "arm64", "-Wl,-dead_strip",
  };
  if (!sdk.empty()) {
    link_cmd.push_back("-isysroot");
    link_cmd.push_back(sdk);
  }
  link_cmd.push_back(tmp_obj);
  for (const auto &xo : opts.extra_objects) link_cmd.push_back(xo);
  if (!rt.empty()) link_cmd.push_back(rt);
  if (opts.link_objc) {
#ifdef AWL_DEFAULT_OBJC_RUNTIME_LIB
    std::error_code ec_o;
    if (std::filesystem::exists(AWL_DEFAULT_OBJC_RUNTIME_LIB, ec_o)) {
      link_cmd.push_back(AWL_DEFAULT_OBJC_RUNTIME_LIB);
    }
#endif
    link_cmd.push_back("-lobjc");
    link_cmd.push_back("-framework");
    link_cmd.push_back("Foundation");
    link_cmd.push_back("-framework");
    link_cmd.push_back("AppKit");
  }
  for (const auto &fw : opts.frameworks) {
    link_cmd.push_back("-framework");
    link_cmd.push_back(fw);
  }
  link_cmd.push_back("-o");
  link_cmd.push_back(out_exe);

  int link_rc = run_subprocess(link_cmd);
  std::error_code rm_ec;
  std::filesystem::remove(tmp_obj, rm_ec);
  if (link_rc != 0) {
    std::cerr << "awlc: linker failed with exit code " << link_rc << "\n";
    return 1;
  }
  return 0;
}
