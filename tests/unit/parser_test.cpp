#include <sstream>

#include "Lexer.h"
#include "Parser.h"
#include "test_harness.h"

using namespace awl;

static ModuleAst parse_src(const std::string &src, SourceManager &sm,
                           StringInterner &interner, DiagnosticEngine &diags) {
  auto id = sm.add_buffer("parse_test.awl", src);
  Lexer lexer(sm, *id, interner, diags);
  Parser parser(sm, *id, lexer.lex_all(), interner, diags);
  return parser.parse_module();
}

AWL_TEST(parser_functions_structs_ownership_and_contracts) {
  SourceManager sm;
  StringInterner interner;
  DiagnosticEngine diags;

  ModuleAst mod = parse_src(
      "import AppKit\n"
      "struct Point {\n"
      "  var x: Float64\n"
      "  var y: Float64\n"
      "}\n"
      "verified func divide(a: UInt32, b: UInt32) -> UInt32\n"
      "  requires b != 0\n"
      "  ensures result == a / b\n"
      "{\n"
      "  return a / b\n"
      "}\n"
      "func update(p: inout Point, q: borrow Point) -> Int {\n"
      "  let v = 1 + 2 * 3\n"
      "  if v > 5 {\n"
      "    p.x = q.x\n"
      "  } else {\n"
      "    p.y = q.y\n"
      "  }\n"
      "  return v\n"
      "}\n",
      sm, interner, diags);

  AWL_CHECK(!diags.has_errors());
  AWL_CHECK_EQ(mod.top_level.size(), 4u);

  std::ostringstream oss;
  print_ast(mod, interner, oss);
  std::string dumped = oss.str();
  AWL_CHECK(dumped.find("Import AppKit") != std::string::npos);
  AWL_CHECK(dumped.find("Struct Point") != std::string::npos);
  AWL_CHECK(dumped.find("Verified Func divide") != std::string::npos);
  AWL_CHECK(dumped.find("(1 + (2 * 3))") != std::string::npos);
}

AWL_TEST(parser_rejects_chained_comparisons) {
  SourceManager sm;
  StringInterner interner;
  DiagnosticEngine diags;

  parse_src("func bad(a: Int, b: Int, c: Int) -> Bool { return a < b < c }\n",
            sm, interner, diags);
  AWL_CHECK(diags.has_errors());
  std::string out = diags.format_all(sm);
  AWL_CHECK(out.find("P0018") != std::string::npos);
}

AWL_TEST(parser_enforces_nesting_depth_cap) {
  SourceManager sm;
  StringInterner interner;
  DiagnosticEngine diags;

  std::string deep = "func f() -> Int { return ";
  for (int i = 0; i < 300; ++i) deep += "(";
  deep += "1";
  for (int i = 0; i < 300; ++i) deep += ")";
  deep += " }\n";

  parse_src(deep, sm, interner, diags);
  AWL_CHECK(diags.has_errors());
  std::string out = diags.format_all(sm);
  AWL_CHECK(out.find("P0001") != std::string::npos);
}

AWL_TEST(parser_recovers_after_malformed_declaration) {
  SourceManager sm;
  StringInterner interner;
  DiagnosticEngine diags;

  ModuleAst mod = parse_src(
      "func broken( { }\n"
      "func good(a: Int) -> Int { return a + 1 }\n",
      sm, interner, diags);
  AWL_CHECK(diags.has_errors());
  bool found_good = false;
  for (DeclId id : mod.top_level) {
    if (mod.decls[id].kind == DeclKind::Func &&
        interner.str(mod.decls[id].name) == "good") {
      found_good = true;
    }
  }
  AWL_CHECK(found_good);
}

AWL_TEST(parser_classes_init_deinit_optional_bindings_and_inline_attr) {
  SourceManager sm;
  StringInterner interner;
  DiagnosticEngine diags;

  ModuleAst mod = parse_src(
      "final class Node {\n"
      "  var value: Int64\n"
      "  var next: Node?\n"
      "  init(value: Int64, next: Node?) {\n"
      "    self.value = value\n"
      "    self.next = next\n"
      "  }\n"
      "  deinit {\n"
      "    printInt(self.value)\n"
      "  }\n"
      "  func read() -> Int64 { return self.value }\n"
      "}\n"
      "@inline(never)\n"
      "func walk(head: Node?) -> Int64 {\n"
      "  var cur: Node? = head\n"
      "  var total: Int64 = 0\n"
      "  while let n = cur {\n"
      "    total += n.read()\n"
      "    if let nxt = n.next {\n"
      "      cur = nxt\n"
      "    } else {\n"
      "      cur = nil\n"
      "    }\n"
      "  }\n"
      "  return total\n"
      "}\n",
      sm, interner, diags);

  AWL_CHECK(!diags.has_errors());
  AWL_CHECK_EQ(mod.top_level.size(), 2u);
  const Decl &fn = mod.decls[mod.top_level[1]];
  AWL_CHECK(has_flag(fn.flags, DeclFlags::NoInline));

  std::ostringstream oss;
  print_ast(mod, interner, oss);
  std::string dumped = oss.str();
  AWL_CHECK(dumped.find("Deinit") != std::string::npos);
  AWL_CHECK(dumped.find("While let n = cur") != std::string::npos);
  AWL_CHECK(dumped.find("If let nxt = n.next") != std::string::npos);
}

int main() { return awl::test::run_all_tests(); }
