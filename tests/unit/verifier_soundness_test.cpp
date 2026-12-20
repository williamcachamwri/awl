#include "Lexer.h"
#include "Parser.h"
#include "Sema.h"
#include "Verifier.h"
#include "test_harness.h"

using namespace awl;

// Regression tests for verifier soundness holes found by audit: each program
// below is a FALSE theorem (or uses an unmodeled construct) and must be
// rejected. A matching TRUE variant must still verify.

static bool verifies(const std::string &src, std::string *out = nullptr) {
  SourceManager sm;
  StringInterner interner;
  TypeRegistry types(interner);
  DiagnosticEngine diags;
  auto id = sm.add_buffer("vs.awl", src);
  Lexer lex(sm, *id, interner, diags);
  Parser parser(sm, *id, lex.lex_all(), interner, diags);
  ModuleAst mod = parser.parse_module();
  Sema sema(mod, interner, types, diags);
  SemaResult sres = sema.analyze();
  if (diags.has_errors()) {
    if (out) *out = diags.format_all(sm);
    return false;
  }
  auto rep = verify_module_contracts(mod, sres, interner, types, diags);
  if (out) *out = diags.format_all(sm);
  return rep.all_proved() && !diags.has_errors();
}

AWL_TEST(verifier_havocs_loop_modified_variables) {
  const char *body =
      "  var i: Int64 = 0\n"
      "  while i < 10 invariant i >= 0 invariant i <= 10 { i += 1 }\n"
      "  return i\n"
      "}\n";
  AWL_CHECK(!verifies(std::string("verified func f() -> Int64 ensures result == 0 {\n") + body));
  AWL_CHECK(verifies(std::string("verified func f() -> Int64 ensures result == 10 {\n") + body));
}

AWL_TEST(verifier_models_all_compound_assignments) {
  const char *body = "{ var y = x\n  y *= 2\n  return y\n}\n";
  AWL_CHECK(!verifies(std::string("verified func f(x: Int64) -> Int64 requires x == 3 ensures result == 2 ") + body));
  AWL_CHECK(verifies(std::string("verified func f(x: Int64) -> Int64 requires x == 3 ensures result == 6 ") + body));
  // Compound assignment overflow must be an obligation.
  AWL_CHECK(!verifies("verified func g(x: Int64) -> Int64 { var y = x\n y += 1\n return y }\n"));
}

AWL_TEST(verifier_break_does_not_imply_negated_condition) {
  AWL_CHECK(!verifies("verified func f() -> Int64 ensures result == 1 {\n"
                      "  while true { break }\n"
                      "  return 0\n"
                      "}\n"));
}

AWL_TEST(verifier_rejects_unmodeled_constructs_instead_of_skipping) {
  AWL_CHECK(!verifies("verified func f() -> Int64 ensures result == 0 {\n"
                      "  var s: Int64 = 0\n"
                      "  for i in 0..<3 { s += 1 }\n"
                      "  return s\n"
                      "}\n"));
}

AWL_TEST(verifier_checks_verified_methods) {
  AWL_CHECK(!verifies("struct S {\n  var a: Int64\n"
                      "  verified func bad() -> Int64 ensures result == 1 { return 0 }\n"
                      "}\n"));
}

AWL_TEST(verifier_inout_assignment_does_not_rewrite_entry_value) {
  // y captures the entry value of x; overwriting x must not change y.
  AWL_CHECK(!verifies("verified func f(x: inout Int64) -> Int64\n"
                      "  requires x == 1\n  ensures result == 5\n"
                      "{ let y = x\n  x = 5\n  return y }\n"));
  AWL_CHECK(verifies("verified func f(x: inout Int64) -> Int64\n"
                     "  requires x == 1\n  ensures result == 1\n"
                     "{ let y = x\n  x = 5\n  return y }\n"));
}

AWL_TEST(verifier_join_does_not_alias_entry_value) {
  AWL_CHECK(!verifies("verified func f(c: Bool, x: inout Int64) -> Int64\n"
                      "  requires x == 7\n  ensures result == 7\n"
                      "{ if c { x = 1 } else { x = 2 }\n  return x }\n"));
}

AWL_TEST(verifier_proves_loop_termination_with_decreases) {
  AWL_CHECK(verifies("verified func count(n: Int64) -> Int64\n"
                     "  requires n >= 0\n  requires n <= 1000\n"
                     "{\n  var i: Int64 = 0\n"
                     "  while i < n invariant i >= 0 invariant i <= n decreases n - i { i += 1 }\n"
                     "  return i\n}\n"));
  // Measure does not decrease: must be rejected.
  std::string out;
  AWL_CHECK(!verifies("verified func spin(n: Int64) -> Int64\n"
                      "  requires n >= 0\n  requires n <= 1000\n"
                      "{\n  var i: Int64 = 0\n"
                      "  while i < n invariant i >= 0 invariant i <= n decreases n + i { i += 1 }\n"
                      "  return i\n}\n",
                      &out));
  AWL_CHECK(out.find("decreases") != std::string::npos);
}

AWL_TEST(verifier_checks_old_inout_postconditions) {
  AWL_CHECK(verifies("verified func bump(x: inout Int64)\n"
                     "  requires x < 1000\n"
                     "  requires x > -1000\n"
                     "  ensures x == old(x) + 1\n"
                     "{\n  x += 1\n}\n"));
  AWL_CHECK(!verifies("verified func badBump(x: inout Int64)\n"
                      "  requires x < 1000\n"
                      "  requires x > -1000\n"
                      "  ensures x == old(x) + 2\n"
                      "{\n  x += 1\n}\n"));
}

int main() { return awl::test::run_all_tests(); }
