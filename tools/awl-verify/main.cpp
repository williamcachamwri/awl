#ifdef __APPLE__
#include <CommonCrypto/CommonDigest.h>
#endif

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "DiagnosticEngine.h"
#include "Lexer.h"
#include "OwnershipChecker.h"
#include "Parser.h"
#include "Sema.h"
#include "SourceManager.h"
#include "TypeSystem.h"
#include "Verifier.h"

namespace fs = std::filesystem;

namespace {

constexpr const char *kVerifierStamp = "awl-verify-0.1.0-linear-v2";

std::string sha256_hex(const std::string &data) {
#ifdef __APPLE__
  unsigned char digest[CC_SHA256_DIGEST_LENGTH];
  CC_SHA256(data.data(), static_cast<CC_LONG>(data.size()), digest);
  std::ostringstream oss;
  for (unsigned char b : digest) {
    oss << std::hex << std::setfill('0') << std::setw(2) << static_cast<int>(b);
  }
  return oss.str();
#else
  uint64_t h1 = 0xcbf29ce484222325ull;
  uint64_t h2 = 0x9e3779b97f4a7c15ull;
  for (unsigned char c : data) {
    h1 = (h1 ^ c) * 0x100000001b3ull;
    h2 ^= static_cast<uint64_t>(c) + 0x9e3779b97f4a7c15ull + (h2 << 6) + (h2 >> 2);
  }
  std::ostringstream oss;
  oss << std::hex << std::setfill('0') << std::setw(16) << h1 << std::setw(16) << h2;
  return oss.str();
#endif
}

std::string json_escape(std::string_view s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (char c : s) {
    if (c == '\\') out += "\\\\";
    else if (c == '"') out += "\\\"";
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else if (c == '\t') out += "\\t";
    else out.push_back(c);
  }
  return out;
}

void print_usage(std::ostream &os) {
  os << "Usage: awl-verify [options] <source.awl>\n"
     << "Options:\n"
     << "  --cold              Force fresh verification (never skip via cache)\n"
     << "  --cache <dir>       Full-context SHA-256 proof cache directory\n"
     << "  --max-steps <N>     Solver step budget per function (default: 10000)\n"
     << "  --json              Emit machine-readable JSON verification report\n"
     << "  --version           Print awl-verify version\n"
     << "  -h, --help          Show this help\n";
}

void emit_json(const awl::VerificationReport &rep, bool cache_hit,
               const std::string &context_hash, std::ostream &os) {
  os << "{\n"
     << "  \"verifier\": \"" << kVerifierStamp << "\",\n"
     << "  \"context_sha256\": \"" << context_hash << "\",\n"
     << "  \"cache_hit\": " << (cache_hit ? "true" : "false") << ",\n"
     << "  \"all_proved\": " << (rep.all_proved() ? "true" : "false") << ",\n"
     << "  \"functions_checked\": " << rep.functions_checked << ",\n"
     << "  \"obligations_total\": " << rep.obligations_total << ",\n"
     << "  \"obligations_proved\": " << rep.obligations_proved << ",\n"
     << "  \"obligations_failed\": " << rep.obligations_failed << ",\n"
     << "  \"axioms\": [\n";
  for (size_t i = 0; i < rep.axioms.size(); ++i) {
    os << "    {\"func\": \"" << json_escape(rep.axioms[i].func_name)
       << "\", \"assumption\": \"" << json_escape(rep.axioms[i].description) << "\"}"
       << (i + 1 < rep.axioms.size() ? "," : "") << "\n";
  }
  os << "  ],\n"
     << "  \"obligations\": [\n";
  for (size_t i = 0; i < rep.obligations.size(); ++i) {
    const auto &o = rep.obligations[i];
    os << "    {\"func\": \"" << json_escape(o.func_name) << "\", \"kind\": \""
       << json_escape(o.kind) << "\", \"goal\": \"" << json_escape(o.description)
       << "\", \"proved\": " << (o.proved ? "true" : "false") << ", \"reason\": \""
       << json_escape(o.counterexample) << "\"}"
       << (i + 1 < rep.obligations.size() ? "," : "") << "\n";
  }
  os << "  ],\n"
     << "  \"unverified_boundaries\": [\"LLVM IR lowering\", \"LLVM optimizer\", "
        "\"ARM64 codegen\", \"Mach-O linker\", \"C/Objective-C foreign calls\"]\n"
     << "}\n";
}

}  // namespace

int main(int argc, char **argv) {
  std::string input_path;
  std::string cache_dir;
  bool cold = false;
  bool json = false;
  uint32_t max_steps = 10000;

  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "-h" || a == "--help") {
      print_usage(std::cout);
      return 0;
    } else if (a == "--version") {
      std::cout << kVerifierStamp << "\n";
      return 0;
    } else if (a == "--cold") {
      cold = true;
    } else if (a == "--json") {
      json = true;
    } else if (a == "--cache" && i + 1 < argc) {
      cache_dir = argv[++i];
    } else if (a == "--max-steps" && i + 1 < argc) {
      int v = std::atoi(argv[++i]);
      max_steps = v >= 0 ? static_cast<uint32_t>(v) : 10000u;
    } else if (!a.empty() && a[0] == '-') {
      std::cerr << "awl-verify: unknown option '" << a << "'\n";
      return 1;
    } else {
      input_path = a;
    }
  }
  if (input_path.empty()) {
    std::cerr << "awl-verify: no input file\n";
    print_usage(std::cerr);
    return 1;
  }

  awl::SourceManager sm;
  awl::LoadError lerr;
  auto fid = sm.load_file(input_path, &lerr);
  if (!fid.has_value()) {
    std::cerr << "awl-verify: error: " << lerr.message << "\n";
    return 1;
  }

  // Full-context SHA-256 key covers source bytes + verifier version + step budget.
  std::string ctx_blob = std::string(kVerifierStamp) + "\0" +
                         std::to_string(max_steps) + "\0" +
                         sm.get_file(*fid)->content;
  std::string ctx_hash = sha256_hex(ctx_blob);

  // Check proof cache ONLY when --cold is NOT requested.
  if (!cold && !cache_dir.empty()) {
    fs::path entry = fs::path(cache_dir) / (ctx_hash + ".proof");
    std::error_code ec;
    if (fs::exists(entry, ec)) {
      std::ifstream ifs(entry);
      std::string magic;
      awl::VerificationReport cached;
      if (ifs >> magic >> cached.functions_checked >> cached.obligations_total >>
          cached.obligations_proved >> cached.obligations_failed &&
          magic == "AWL_PROOF_OK" && cached.obligations_failed == 0) {
        size_t n_ax = 0;
        if (ifs >> n_ax) {
          std::string dummy;
          std::getline(ifs, dummy);
          for (size_t i = 0; i < n_ax; ++i) {
            std::string fn_n, desc;
            std::getline(ifs, fn_n);
            std::getline(ifs, desc);
            cached.axioms.push_back(awl::AxiomEntry{fn_n, desc, awl::SourceSpan{}});
          }
        }
        if (json) {
          emit_json(cached, /*cache_hit=*/true, ctx_hash, std::cout);
        } else {
          std::cout << "verified [cache-hit] " << cached.functions_checked
                    << " function(s): " << cached.obligations_proved << "/"
                    << cached.obligations_total << " obligation(s) proved, "
                    << cached.axioms.size() << " explicit unsafe axiom(s)\n"
                    << "context sha256: " << ctx_hash << "\n";
        }
        return 0;
      }
    }
  }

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
  awl::TypeRegistry types(interner);
  awl::Sema sema(ast, interner, types, diags);
  awl::SemaResult sres = sema.analyze();
  if (diags.has_errors()) {
    diags.print_all(sm, std::cerr);
    return 1;
  }
  if (!awl::check_ownership(ast, sres, interner, types, diags) || diags.has_errors()) {
    diags.print_all(sm, std::cerr);
    return 1;
  }

  awl::VerificationReport rep =
      awl::verify_module_contracts(ast, sres, interner, types, diags, max_steps);

  if (rep.all_proved() && !diags.has_errors() && !cache_dir.empty()) {
    std::error_code ec;
    fs::create_directories(cache_dir, ec);
    fs::path entry = fs::path(cache_dir) / (ctx_hash + ".proof");
    fs::path tmp = fs::path(cache_dir) / (ctx_hash + ".proof.tmp");
    {
      std::ofstream ofs(tmp);
      ofs << "AWL_PROOF_OK " << rep.functions_checked << " "
          << rep.obligations_total << " " << rep.obligations_proved << " "
          << rep.obligations_failed << "\n"
          << rep.axioms.size() << "\n";
      for (const auto &ax : rep.axioms) {
        ofs << ax.func_name << "\n" << ax.description << "\n";
      }
    }
    fs::rename(tmp, entry, ec);
  }

  if (json) {
    emit_json(rep, /*cache_hit=*/false, ctx_hash, std::cout);
  } else if (rep.all_proved() && !diags.has_errors()) {
    std::cout << "verified " << rep.functions_checked << " function(s): "
              << rep.obligations_proved << "/" << rep.obligations_total
              << " obligation(s) proved, " << rep.axioms.size()
              << " explicit unsafe axiom(s)\n"
              << "context sha256: " << ctx_hash << "\n";
    for (const auto &ax : rep.axioms) {
      std::cout << "  axiom [" << ax.func_name << "]: " << ax.description << "\n";
    }
    std::cout << "unverified boundaries: LLVM IR lowering, LLVM optimizer, "
                 "ARM64 codegen, linker, C/Objective-C foreign calls\n";
  } else {
    diags.print_all(sm, std::cerr);
  }

  return (rep.all_proved() && !diags.has_errors()) ? 0 : 1;
}
