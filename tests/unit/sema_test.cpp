#include <chrono>

#include "Lexer.h"
#include "Parser.h"
#include "Sema.h"
#include "test_harness.h"

using namespace awl;

static SemaResult run_sema(const std::string &src, SourceManager &sm,
                           StringInterner &interner, DiagnosticEngine &diags,
                           TypeRegistry &types) {
  auto id = sm.add_buffer("sema_test.awl", src);
  Lexer lexer(sm, *id, interner, diags);
  Parser parser(sm, *id, lexer.lex_all(), interner, diags);
  ModuleAst mod = parser.parse_module();
  Sema sema(mod, interner, types, diags);
  return sema.analyze();
}

AWL_TEST(sema_structs_enums_and_checked_arithmetic) {
  SourceManager sm;
  StringInterner interner;
  DiagnosticEngine diags;
  TypeRegistry types(interner);

  auto res = run_sema(
      "enum Mode { case fast; case safe }\n"
      "struct Point { var x: Float64; var y: Float64 }\n"
      "func distSq(a: Point, b: Point) -> Float64 {\n"
      "  let dx = a.x - b.x\n"
      "  let dy = a.y - b.y\n"
      "  let m = Mode.fast\n"
      "  return dx * dx + dy * dy\n"
      "}\n",
      sm, interner, diags, types);

  AWL_CHECK(!diags.has_errors());
  TypeId pt_id = res.named_types[interner.intern("Point")];
  AWL_CHECK_EQ(types.info(pt_id).size, 16u);
  AWL_CHECK_EQ(types.info(pt_id).align, 8u);
}

AWL_TEST(sema_rejects_implicit_numeric_conversion_and_immutability) {
  SourceManager sm;
  StringInterner interner;
  TypeRegistry types(interner);

  {
    DiagnosticEngine d;
    run_sema("func f(a: Int32, b: Int64) -> Int64 { return a + b }\n",
             sm, interner, d, types);
    AWL_CHECK(d.has_errors());
  }
  {
    DiagnosticEngine d;
    run_sema("func f() -> Int { let x = 1; x = 2; return x }\n",
             sm, interner, d, types);
    AWL_CHECK(d.has_errors());
  }
  {
    DiagnosticEngine d;
    run_sema("struct Cycle { var next: Cycle }\n", sm, interner, d, types);
    AWL_CHECK(d.has_errors());
  }
  {
    DiagnosticEngine d;
    run_sema("func f() { assume true }\n", sm, interner, d, types);
    AWL_CHECK(d.has_errors());
  }
  {
    DiagnosticEngine d;
    run_sema("extern func puts(s: RawPointer) -> Int32;\n"
             "func f(p: RawPointer) { puts(s: p) }\n",
             sm, interner, d, types);
    AWL_CHECK(d.has_errors());
  }
}

AWL_TEST(sema_linear_scaling_on_100_term_expression_chain) {
  SourceManager sm;
  StringInterner interner;
  DiagnosticEngine diags;
  TypeRegistry types(interner);

  std::string src = "func chain(x: Int) -> Int { return x";
  for (int i = 1; i <= 100; ++i) src += " + " + std::to_string(i);
  src += " }\n";

  auto t0 = std::chrono::steady_clock::now();
  run_sema(src, sm, interner, diags, types);
  auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0)
                .count();
  AWL_CHECK(!diags.has_errors());
  AWL_CHECK(ms < 100);
}

int main() { return awl::test::run_all_tests(); }
