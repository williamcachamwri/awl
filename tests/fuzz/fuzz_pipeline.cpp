#include <cstddef>
#include <cstdint>
#include <string>

#include "AwlIR.h"
#include "DiagnosticEngine.h"
#include "Lexer.h"
#include "Optimizer.h"
#include "OwnershipChecker.h"
#include "Parser.h"
#include "Sema.h"
#include "SourceManager.h"
#include "TypeSystem.h"
#include "Verifier.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size > 16384) return 0;
  std::string input(reinterpret_cast<const char *>(data), size);

  awl::SourceManager sm;
  auto fid = sm.add_buffer("fuzz.awl", std::move(input));
  if (!fid.has_value()) return 0;

  awl::StringInterner interner;
  awl::DiagnosticEngine diags(/*max_errors=*/32);

  awl::Lexer lexer(sm, *fid, interner, diags);
  awl::LexResult lex = lexer.lex_all();
  if (diags.has_errors()) return 0;

  awl::Parser parser(sm, *fid, std::move(lex), interner, diags);
  awl::ModuleAst ast = parser.parse_module();
  if (diags.has_errors()) return 0;

  awl::TypeRegistry types(interner);
  awl::Sema sema(ast, interner, types, diags);
  awl::SemaResult sres = sema.analyze();
  if (diags.has_errors()) return 0;

  awl::check_ownership(ast, sres, interner, types, diags);
  if (diags.has_errors()) return 0;

  awl::verify_module_contracts(ast, sres, interner, types, diags, /*max_steps=*/500);
  if (diags.has_errors()) return 0;

  awl::IrModule ir = awl::lower_to_ir(ast, sres, interner, types, diags);
  if (awl::verify_ir(ir, types, diags)) {
    awl::optimize_ir(ir, types, diags);
  }
  return 0;
}
