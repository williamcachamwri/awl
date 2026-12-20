#include <sstream>

#include "AwlIR.h"
#include "Lexer.h"
#include "Optimizer.h"
#include "Parser.h"
#include "Sema.h"
#include "test_harness.h"

using namespace awl;

AWL_TEST(ir_lowering_verification_and_constant_folding) {
  SourceManager sm;
  StringInterner interner;
  DiagnosticEngine diags;
  TypeRegistry types(interner);

  auto id = sm.add_buffer("ir.awl",
                          "func calc() -> Int {\n"
                          "  let a = 2 + 3 * 4\n"
                          "  return a\n"
                          "}\n");
  Lexer lex(sm, *id, interner, diags);
  Parser parser(sm, *id, lex.lex_all(), interner, diags);
  ModuleAst mod = parser.parse_module();
  Sema sema(mod, interner, types, diags);
  SemaResult sres = sema.analyze();
  AWL_CHECK(!diags.has_errors());

  IrModule ir = lower_to_ir(mod, sres, interner, types, diags);
  AWL_CHECK(verify_ir(ir, types, diags));
  AWL_CHECK(!diags.has_errors());

  OptStats st = optimize_ir(ir, types, diags);
  AWL_CHECK(!diags.has_errors());
  AWL_CHECK(st.constants_folded >= 2u);

  std::ostringstream oss;
  print_ir(ir, types, oss);
  AWL_CHECK(oss.str().find("const_int 14") != std::string::npos);
}

AWL_TEST(ir_verifier_rejects_malformed_ir) {
  StringInterner interner;
  TypeRegistry types(interner);

  // Case 1: missing block terminator
  {
    DiagnosticEngine d;
    IrModule ir;
    IrFunction fn;
    fn.name = "bad_missing_term";
    fn.return_type = types.void_ty();
    BlockId bb = fn.new_block("entry");
    IrInst ci;
    ci.op = IrOp::ConstInt;
    ci.result = fn.new_value(types.i64_ty());
    ci.type = types.i64_ty();
    fn.blocks[bb].insts.push_back(ci);
    ir.functions.push_back(std::move(fn));
    AWL_CHECK(!verify_ir(ir, types, d));
    AWL_CHECK(d.has_errors());
  }

  // Case 2: duplicate SSA definition
  {
    DiagnosticEngine d;
    IrModule ir;
    IrFunction fn;
    fn.name = "bad_dup_ssa";
    fn.return_type = types.void_ty();
    BlockId bb = fn.new_block("entry");
    ValueId v = fn.new_value(types.i64_ty());
    IrInst a;
    a.op = IrOp::ConstInt;
    a.result = v;
    a.type = types.i64_ty();
    IrInst b = a;
    IrInst r;
    r.op = IrOp::Ret;
    r.type = types.void_ty();
    fn.blocks[bb].insts = {a, b, r};
    ir.functions.push_back(std::move(fn));
    AWL_CHECK(!verify_ir(ir, types, d));
    AWL_CHECK(d.has_errors());
  }

  // Case 3: cond_br with non-Bool condition
  {
    DiagnosticEngine d;
    IrModule ir;
    IrFunction fn;
    fn.name = "bad_condbr";
    fn.return_type = types.void_ty();
    BlockId bb = fn.new_block("entry");
    ValueId v = fn.new_value(types.i64_ty());
    IrInst a;
    a.op = IrOp::ConstInt;
    a.result = v;
    a.type = types.i64_ty();
    IrInst cbr;
    cbr.op = IrOp::CondBr;
    cbr.type = types.void_ty();
    cbr.operands = {v};
    cbr.target_bb = bb;
    cbr.else_bb = bb;
    fn.blocks[bb].insts = {a, cbr};
    ir.functions.push_back(std::move(fn));
    AWL_CHECK(!verify_ir(ir, types, d));
    AWL_CHECK(d.has_errors());
  }
}

AWL_TEST(optimizer_does_not_fold_overflowing_checked_add) {
  SourceManager sm;
  StringInterner interner;
  DiagnosticEngine diags;
  TypeRegistry types(interner);

  // 9223372036854775807 + 1 overflows Int64; optimizer must preserve add_checked!
  auto id = sm.add_buffer("ovf.awl",
                          "func ovf() -> Int {\n"
                          "  return 9223372036854775807 + 1\n"
                          "}\n");
  Lexer lex(sm, *id, interner, diags);
  Parser parser(sm, *id, lex.lex_all(), interner, diags);
  ModuleAst mod = parser.parse_module();
  Sema sema(mod, interner, types, diags);
  SemaResult sres = sema.analyze();
  IrModule ir = lower_to_ir(mod, sres, interner, types, diags);
  OptStats st = optimize_ir(ir, types, diags);
  AWL_CHECK(!diags.has_errors());
  AWL_CHECK_EQ(st.constants_folded, 0u);
}

AWL_TEST(ir_classes_methods_arc_and_borrow_suppression) {
  SourceManager sm;
  StringInterner interner;
  DiagnosticEngine diags;
  TypeRegistry types(interner);

  auto id = sm.add_buffer(
      "arc.awl",
      "final class Node {\n"
      "  var value: Int64\n"
      "  var next: Node?\n"
      "  init(value: Int64, next: Node?) {\n"
      "    self.value = value\n"
      "    self.next = next\n"
      "  }\n"
      "  func doubled() -> Int64 { return self.value * 2 }\n"
      "}\n"
      "func readBorrowing(node: borrow Node) -> Int64 {\n"
      "  return node.doubled()\n"
      "}\n"
      "func makeAndSum() -> Int64 {\n"
      "  let a = Node(value: 21, next: nil)\n"
      "  return readBorrowing(node: borrow a)\n"
      "}\n");
  Lexer lex(sm, *id, interner, diags);
  Parser parser(sm, *id, lex.lex_all(), interner, diags);
  ModuleAst mod = parser.parse_module();
  Sema sema(mod, interner, types, diags);
  SemaResult sres = sema.analyze();
  AWL_CHECK(!diags.has_errors());

  IrModule ir = lower_to_ir(mod, sres, interner, types, diags);
  AWL_CHECK(verify_ir(ir, types, diags));
  AWL_CHECK(!diags.has_errors());

  // Verify synthesized awl_deinit_Node exists and readBorrowing has ZERO retain/release
  bool saw_deinit = false;
  bool saw_borrow_fn = false;
  for (const IrFunction &fn : ir.functions) {
    if (fn.link_name == "awl_deinit_Node") saw_deinit = true;
    if (fn.link_name == "awl_fn_readBorrowing") {
      saw_borrow_fn = true;
      for (const IrBlock &bb : fn.blocks) {
        for (const IrInst &inst : bb.insts) {
          AWL_CHECK(inst.op != IrOp::Retain);
          AWL_CHECK(inst.op != IrOp::Release);
        }
      }
    }
  }
  AWL_CHECK(saw_deinit);
  AWL_CHECK(saw_borrow_fn);
}

int main() { return awl::test::run_all_tests(); }
