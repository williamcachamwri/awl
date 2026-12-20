#include "Lexer.h"
#include "OwnershipChecker.h"
#include "Parser.h"
#include "Sema.h"
#include "test_harness.h"

using namespace awl;

static bool run_ownership(const std::string &src, std::string *diag_out = nullptr) {
  SourceManager sm;
  StringInterner interner;
  DiagnosticEngine diags;
  TypeRegistry types(interner);
  auto id = sm.add_buffer("own.awl", src);
  Lexer lex(sm, *id, interner, diags);
  Parser parser(sm, *id, lex.lex_all(), interner, diags);
  ModuleAst mod = parser.parse_module();
  Sema sema(mod, interner, types, diags);
  SemaResult sres = sema.analyze();
  bool ok = !diags.has_errors() && check_ownership(mod, sres, interner, types, diags);
  if (diag_out) *diag_out = diags.format_all(sm);
  return ok;
}

AWL_TEST(ownership_valid_borrow_move_and_reinit) {
  std::string out;
  bool ok = run_ownership(
      "noncopyable struct FileHandle { var fd: Int32 }\n"
      "func inspect(h: borrow FileHandle) -> Int32 { return h.fd }\n"
      "func closeHandle(h: move FileHandle) {}\n"
      "func valid() -> Int32 {\n"
      "  var h = FileHandle(fd: 7)\n"
      "  let v = inspect(h: borrow h)\n"
      "  closeHandle(h: move h)\n"
      "  h = FileHandle(fd: 9)\n"
      "  let v2 = inspect(h: borrow h)\n"
      "  closeHandle(h: move h)\n"
      "  return v + v2\n"
      "}\n",
      &out);
  AWL_CHECK(ok);
}

AWL_TEST(ownership_rejects_use_after_move_and_double_move) {
  std::string out;
  AWL_CHECK(!run_ownership(
      "noncopyable struct FileHandle { var fd: Int32 }\n"
      "func closeHandle(h: move FileHandle) {}\n"
      "func bad() -> Int32 {\n"
      "  let h = FileHandle(fd: 3)\n"
      "  closeHandle(h: move h)\n"
      "  return h.fd\n"
      "}\n",
      &out));
  AWL_CHECK(out.find("O0002") != std::string::npos);

  out.clear();
  AWL_CHECK(!run_ownership(
      "noncopyable struct FileHandle { var fd: Int32 }\n"
      "func closeHandle(h: move FileHandle) {}\n"
      "func badDouble() {\n"
      "  let h = FileHandle(fd: 3)\n"
      "  closeHandle(h: move h)\n"
      "  closeHandle(h: move h)\n"
      "}\n",
      &out));
  AWL_CHECK(out.find("O0002") != std::string::npos);
}

AWL_TEST(ownership_rejects_uninitialized_and_conditional_init) {
  std::string out;
  AWL_CHECK(!run_ownership(
      "func badUninit(cond: Bool) -> Int {\n"
      "  var x: Int\n"
      "  if cond { x = 10 }\n"
      "  return x\n"
      "}\n",
      &out));
  AWL_CHECK(out.find("O0001") != std::string::npos);
}

AWL_TEST(ownership_rejects_conflicting_inout_aliasing) {
  std::string out;
  AWL_CHECK(!run_ownership(
      "func swapAdd(a: inout Int, b: inout Int) { a += b }\n"
      "func badAlias() -> Int {\n"
      "  var x: Int = 5\n"
      "  swapAdd(a: inout x, b: inout x)\n"
      "  return x\n"
      "}\n",
      &out));
  AWL_CHECK(out.find("O0003") != std::string::npos);
}

AWL_TEST(ownership_rejects_moving_or_returning_borrowed_noncopyable) {
  std::string out;
  AWL_CHECK(!run_ownership(
      "noncopyable struct FileHandle { var fd: Int32 }\n"
      "func escape(h: borrow FileHandle) -> FileHandle { return h }\n",
      &out));
  AWL_CHECK(out.find("O0006") != std::string::npos);

  out.clear();
  AWL_CHECK(!run_ownership(
      "noncopyable struct FileHandle { var fd: Int32 }\n"
      "func closeHandle(h: move FileHandle) {}\n"
      "func steal(h: borrow FileHandle) { closeHandle(h: move h) }\n",
      &out));
  AWL_CHECK(out.find("O0004") != std::string::npos);
}

AWL_TEST(ownership_rejects_move_inside_loop) {
  std::string out;
  AWL_CHECK(!run_ownership(
      "noncopyable struct FileHandle { var fd: Int32 }\n"
      "func closeHandle(h: move FileHandle) {}\n"
      "func badLoop(n: Int) {\n"
      "  let h = FileHandle(fd: 1)\n"
      "  var i: Int = 0\n"
      "  while i < n {\n"
      "    closeHandle(h: move h)\n"
      "    i += 1\n"
      "  }\n"
      "}\n",
      &out));
  AWL_CHECK(out.find("O0002") != std::string::npos);
}

AWL_TEST(ownership_checks_class_methods_and_optional_bindings) {
  std::string out;
  AWL_CHECK(run_ownership(
      "final class Node {\n"
      "  var value: Int64\n"
      "  var next: Node?\n"
      "  init(value: Int64, next: Node?) { self.value = value; self.next = next }\n"
      "  func read() -> Int64 { return self.value }\n"
      "}\n"
      "func readBorrow(n: borrow Node) -> Int64 { return n.read() }\n"
      "func walk(head: Node?) -> Int64 {\n"
      "  var cur: Node? = head\n"
      "  var sum: Int64 = 0\n"
      "  while let n = cur {\n"
      "    sum += readBorrow(n: borrow n)\n"
      "    cur = n.next\n"
      "  }\n"
      "  return sum\n"
      "}\n",
      &out));

  // Verify ownership checker runs inside class methods too
  out.clear();
  AWL_CHECK(!run_ownership(
      "noncopyable struct Token { var id: Int64 }\n"
      "func consume(t: move Token) {}\n"
      "class Holder {\n"
      "  var x: Int64\n"
      "  func bad() -> Int64 {\n"
      "    let t = Token(id: 1)\n"
      "    consume(t: move t)\n"
      "    return t.id\n"
      "  }\n"
      "}\n",
      &out));
  AWL_CHECK(out.find("O0002") != std::string::npos);
}

int main() { return awl::test::run_all_tests(); }
