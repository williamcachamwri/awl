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

AWL_TEST(sema_classes_methods_init_deinit_and_niche_optionals) {
  SourceManager sm;
  StringInterner interner;
  DiagnosticEngine diags;
  TypeRegistry types(interner);

  auto res = run_sema(
      "final class Node {\n"
      "  var value: Int64\n"
      "  var next: Node?\n"
      "  init(value: Int64, next: Node?) {\n"
      "    self.value = value\n"
      "    self.next = next\n"
      "  }\n"
      "  deinit {\n"
      "    let v = self.value\n"
      "    printInt(v)\n"
      "  }\n"
      "  func doubled() -> Int64 { return self.value * 2 }\n"
      "}\n"
      "func walk(_ head: Node?) -> Int64 {\n"
      "  var cur: Node? = head\n"
      "  var total: Int64 = 0\n"
      "  while let n = cur {\n"
      "    total = total &+ n.doubled()\n"
      "    if cur != nil {\n"
      "      cur = n.next\n"
      "    }\n"
      "  }\n"
      "  return total\n"
      "}\n",
      sm, interner, diags, types);

  AWL_CHECK(!diags.has_errors());
  TypeId node_ty = res.named_types[interner.intern("Node")];
  // 16B header + 8B Int64 + 8B Node? = 32B heap instance, 8B reference size
  AWL_CHECK_EQ(types.info(node_ty).size, 8u);
  AWL_CHECK_EQ(types.info(node_ty).instance_size, 32u);
  AWL_CHECK_EQ(types.info(node_ty).instance_align, 8u);
  TypeId opt_node = types.intern_optional(node_ty);
  AWL_CHECK(types.is_niche_optional(opt_node));
  AWL_CHECK_EQ(types.info(opt_node).size, 8u);
  AWL_CHECK(types.is_awl_refcounted(node_ty));
  AWL_CHECK(types.is_awl_refcounted(opt_node));
}

AWL_TEST(sema_checks_for_in_ranges_and_rejects_escape_from_defer) {
  SourceManager sm;
  StringInterner interner;
  TypeRegistry types(interner);

  {
    DiagnosticEngine d;
    run_sema("func f() -> Int {\n"
             "  var s: Int = 0\n"
             "  for i in 1...10 { s += i }\n"
             "  for _ in 0..<5 { s += 1 }\n"
             "  return s\n"
             "}\n",
             sm, interner, d, types);
    AWL_CHECK(!d.has_errors());
  }
  {
    DiagnosticEngine d;
    run_sema("func badDefer() -> Int { defer { return 1 }; return 0 }\n",
             sm, interner, d, types);
    AWL_CHECK(d.has_errors());
  }
  {
    DiagnosticEngine d;
    run_sema("func badDeferBreak() { for i in 0..<3 { defer { break } } }\n",
             sm, interner, d, types);
    AWL_CHECK(d.has_errors());
  }
}

AWL_TEST(sema_payload_enums_and_exhaustive_switch) {
  SourceManager sm;
  StringInterner interner;
  TypeRegistry types(interner);

  {
    DiagnosticEngine d;
    run_sema(
        "enum Shape {\n"
        "  case empty\n"
        "  case rect(Float64, Float64)\n"
        "  case circle(Float64)\n"
        "  func area() -> Float64 {\n"
        "    switch self {\n"
        "      case .empty: return 0.0\n"
        "      case .rect(let w, let h): return w * h\n"
        "      case .circle(let r): return 3.141592653589793 * r * r\n"
        "    }\n"
        "  }\n"
        "}\n",
        sm, interner, d, types);
    AWL_CHECK(!d.has_errors());
  }
  {
    // Non-exhaustive enum switch MUST be rejected with S0025
    DiagnosticEngine d;
    run_sema(
        "enum Color { case red; case green; case blue }\n"
        "func code(c: Color) -> Int {\n"
        "  switch c {\n"
        "    case .red: return 1\n"
        "    case .green: return 2\n"
        "  }\n"
        "}\n",
        sm, interner, d, types);
    AWL_CHECK(d.has_errors());
    AWL_CHECK(d.format_all(sm).find("S0025") != std::string::npos);
  }
  {
    // Duplicate case MUST be rejected with S0026
    DiagnosticEngine d;
    run_sema(
        "enum Color { case red; case blue }\n"
        "func dup(c: Color) -> Int {\n"
        "  switch c {\n"
        "    case .red: return 1\n"
        "    case .red: return 2\n"
        "    case .blue: return 3\n"
        "  }\n"
        "}\n",
        sm, interner, d, types);
    AWL_CHECK(d.has_errors());
    AWL_CHECK(d.format_all(sm).find("S0026") != std::string::npos);
  }
}

AWL_TEST(sema_typed_throws_try_and_do_catch) {
  SourceManager sm;
  StringInterner interner;
  TypeRegistry types(interner);

  {
    DiagnosticEngine d;
    run_sema(
        "enum Err { case bad(Int64) }\n"
        "func fail(x: Int64) throws(Err) -> Int64 {\n"
        "  if x < 0 { throw Err.bad(x) }\n"
        "  return x\n"
        "}\n"
        "func caller() -> Int64 {\n"
        "  do {\n"
        "    return try fail(x: -1)\n"
        "  } catch e {\n"
        "    switch e { case .bad(let v): return v }\n"
        "  }\n"
        "}\n",
        sm, interner, d, types);
    AWL_CHECK(!d.has_errors());
  }
  {
    // Missing 'try' must fail with S0027
    DiagnosticEngine d;
    run_sema(
        "enum Err { case bad }\n"
        "func f() throws(Err) -> Int { return 1 }\n"
        "func g() throws(Err) -> Int { return f() }\n",
        sm, interner, d, types);
    AWL_CHECK(d.has_errors());
    AWL_CHECK(d.format_all(sm).find("S0027") != std::string::npos);
  }
  {
    // Mismatched typed error must fail with S0018
    DiagnosticEngine d;
    run_sema(
        "enum E1 { case a }\n"
        "enum E2 { case b }\n"
        "func f() throws(E1) -> Int { throw E1.a }\n"
        "func g() throws(E2) -> Int { return try f() }\n",
        sm, interner, d, types);
    AWL_CHECK(d.has_errors());
    AWL_CHECK(d.format_all(sm).find("S0018") != std::string::npos);
  }
}

AWL_TEST(sema_bounded_generics_and_specialization_cache) {
  SourceManager sm;
  StringInterner interner;
  TypeRegistry types(interner);

  {
    DiagnosticEngine d;
    auto res = run_sema(
        "struct Pair<A, B> { var first: A; var second: B }\n"
        "func identity<T>(x: T) -> T { return x }\n"
        "func flip<A, B>(p: Pair<A, B>) -> Pair<B, A> {\n"
        "  return Pair(first: p.second, second: p.first)\n"
        "}\n"
        "func run() -> Int64 {\n"
        "  let a = identity(x: 10)\n"
        "  let b = identity(x: 20)\n"
        "  let p: Pair<Int64, Float64> = Pair(first: a + b, second: 3.5)\n"
        "  let q = flip(p: p)\n"
        "  return q.second\n"
        "}\n",
        sm, interner, d, types);
    AWL_CHECK(!d.has_errors());
    // identity<Int64> called twice must cache to 1 specialization; flip<Int64, Float64> is 1 more => 2 total
    AWL_CHECK_EQ(res.specializations.size(), 2u);
  }
  {
    // Unbounded recursive generic expansion must hit depth cap 64 (S0028)
    DiagnosticEngine d;
    run_sema(
        "struct Wrap<T> { var inner: T }\n"
        "func blowup<T>(x: T) -> Int { return blowup(x: Wrap(inner: x)) }\n"
        "func trigger() -> Int { return blowup(x: 1) }\n",
        sm, interner, d, types);
    AWL_CHECK(d.has_errors());
    AWL_CHECK(d.format_all(sm).find("S0028") != std::string::npos);
  }
}

int main() { return awl::test::run_all_tests(); }
