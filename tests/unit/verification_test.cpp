#include "Lexer.h"
#include "Parser.h"
#include "Sema.h"
#include "Verifier.h"
#include "test_harness.h"

using namespace awl;

static VerificationReport run_verify(const std::string &src,
                                     DiagnosticEngine &diags,
                                     SourceManager &sm,
                                     uint32_t max_steps = 10000) {
  StringInterner interner;
  TypeRegistry types(interner);
  auto id = sm.add_buffer("verify.awl", src);
  Lexer lex(sm, *id, interner, diags);
  Parser parser(sm, *id, lex.lex_all(), interner, diags);
  ModuleAst mod = parser.parse_module();
  Sema sema(mod, interner, types, diags);
  SemaResult sres = sema.analyze();
  return verify_module_contracts(mod, sres, interner, types, diags, max_steps);
}

AWL_TEST(verify_accepts_valid_divide_clamp_and_branch_abs) {
  SourceManager sm;
  DiagnosticEngine diags;
  auto rep = run_verify(
      "verified func divide(a: UInt32, b: UInt32) -> UInt32\n"
      "  requires b != 0\n"
      "  ensures result == a / b\n"
      "{\n"
      "  return a / b\n"
      "}\n"
      "verified func clampAdd(a: UInt32, b: UInt32) -> UInt32\n"
      "  requires a <= 1000\n"
      "  requires b <= 1000\n"
      "  ensures result <= 2000\n"
      "{\n"
      "  return a + b\n"
      "}\n"
      "verified func absVal(x: Int32) -> Int32\n"
      "  requires x > -1000\n"
      "  requires x < 1000\n"
      "  ensures result >= 0\n"
      "{\n"
      "  if x < 0 {\n"
      "    return -x\n"
      "  } else {\n"
      "    return x\n"
      "  }\n"
      "}\n"
      "verified func callDivide(x: UInt32) -> UInt32 {\n"
      "  return divide(a: x, b: 5)\n"
      "}\n",
      diags, sm);

  AWL_CHECK(!diags.has_errors());
  AWL_CHECK_EQ(rep.functions_checked, 4u);
  AWL_CHECK(rep.all_proved());
  AWL_CHECK(rep.obligations_proved >= 6u);
}

AWL_TEST(verify_rejects_missing_div_by_zero_precondition) {
  SourceManager sm;
  DiagnosticEngine diags;
  auto rep = run_verify(
      "verified func badDivide(a: UInt32, b: UInt32) -> UInt32 {\n"
      "  return a / b\n"
      "}\n",
      diags, sm);

  AWL_CHECK(diags.has_errors());
  AWL_CHECK(!rep.all_proved());
  AWL_CHECK(diags.format_all(sm).find("div_zero") != std::string::npos);
}

AWL_TEST(verify_rejects_intentionally_false_theorems_and_postconditions) {
  {
    SourceManager sm;
    DiagnosticEngine diags;
    auto rep = run_verify(
        "verified func falsePost(x: Int32) -> Int32\n"
        "  ensures result == x + 1\n"
        "{\n"
        "  return x\n"
        "}\n",
        diags, sm);
    AWL_CHECK(diags.has_errors());
    AWL_CHECK(!rep.all_proved());
  }
  {
    SourceManager sm;
    DiagnosticEngine diags;
    auto rep = run_verify(
        "verified func falseAssert() {\n"
        "  assert 1 == 2\n"
        "}\n",
        diags, sm);
    AWL_CHECK(diags.has_errors());
    AWL_CHECK(!rep.all_proved());
  }
  {
    SourceManager sm;
    DiagnosticEngine diags;
    auto rep = run_verify(
        "verified func badOverflow(a: UInt32, b: UInt32) -> UInt32 {\n"
        "  return a + b\n"
        "}\n",
        diags, sm);
    AWL_CHECK(diags.has_errors());
    AWL_CHECK(!rep.all_proved());
    AWL_CHECK(diags.format_all(sm).find("overflow") != std::string::npos);
  }
  {
    SourceManager sm;
    DiagnosticEngine diags;
    auto rep = run_verify(
        "verified func divide(a: UInt32, b: UInt32) -> UInt32\n"
        "  requires b != 0\n"
        "{ return a / b }\n"
        "verified func badCall(x: UInt32) -> UInt32 {\n"
        "  return divide(a: x, b: 0)\n"
        "}\n",
        diags, sm);
    AWL_CHECK(diags.has_errors());
    AWL_CHECK(!rep.all_proved());
    AWL_CHECK(diags.format_all(sm).find("call_precondition") != std::string::npos);
  }
}

AWL_TEST(verify_tracks_explicit_unsafe_axioms_and_rejects_unverified_calls) {
  {
    SourceManager sm;
    DiagnosticEngine diags;
    auto rep = run_verify(
        "verified func withAxiom(a: UInt32, b: UInt32) -> UInt32 {\n"
        "  unsafe { assume b != 0 }\n"
        "  return a / b\n"
        "}\n",
        diags, sm);
    AWL_CHECK(!diags.has_errors());
    AWL_CHECK_EQ(rep.axioms.size(), 1u);
  }
  {
    SourceManager sm;
    DiagnosticEngine diags;
    auto rep = run_verify(
        "func helper(x: Int32) -> Int32 { return x }\n"
        "verified func callsUnverified(x: Int32) -> Int32 {\n"
        "  return helper(x: x)\n"
        "}\n",
        diags, sm);
    AWL_CHECK(diags.has_errors());
    AWL_CHECK(!rep.all_proved());
  }
}

AWL_TEST(verify_enforces_step_budget) {
  SourceManager sm;
  DiagnosticEngine diags;
  auto rep = run_verify(
      "verified func tinyBudget(x: Int32) -> Int32\n"
      "  requires x >= 0\n"
      "  ensures result >= 0\n"
      "{ return x }\n",
      diags, sm, /*max_steps=*/0);
  AWL_CHECK(diags.has_errors());
  AWL_CHECK(!rep.all_proved());
}

int main() { return awl::test::run_all_tests(); }
