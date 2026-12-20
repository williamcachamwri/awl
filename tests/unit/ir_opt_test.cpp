#include <sstream>

#include "AwlIR.h"
#include "Interpreter.h"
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

AWL_TEST(differential_ir_interpreter_matches_before_and_after_optimization) {
  SourceManager sm;
  StringInterner interner;
  DiagnosticEngine diags;
  TypeRegistry types(interner);

  auto id = sm.add_buffer(
      "diff.awl",
      "final class Box {\n"
      "  var v: Int64\n"
      "  var next: Box?\n"
      "  init(v: Int64, next: Box?) { self.v = v; self.next = next }\n"
      "}\n"
      "func consume(b: move Box) -> Int64 { return b.v * 2 }\n"
      "func runWork(n: Int64) -> Int64 {\n"
      "  var head: Box? = nil\n"
      "  for i in 1...n {\n"
      "    head = Box(v: i, next: head)\n"
      "  }\n"
      "  var sum: Int64 = 0\n"
      "  var cur: Box? = head\n"
      "  while let b = cur {\n"
      "    sum += b.v\n"
      "    cur = b.next\n"
      "  }\n"
      "  let single = Box(v: 7, next: nil)\n"
      "  sum += consume(b: move single)\n"
      "  if true { sum += 100 } else { sum += 999 }\n"
      "  return sum\n"
      "}\n");

  Lexer lex(sm, *id, interner, diags);
  Parser parser(sm, *id, lex.lex_all(), interner, diags);
  ModuleAst mod = parser.parse_module();
  Sema sema(mod, interner, types, diags);
  SemaResult sres = sema.analyze();
  AWL_CHECK(!diags.has_errors());

  IrModule unopt = lower_to_ir(mod, sres, interner, types, diags);
  AWL_CHECK(verify_ir(unopt, types, diags));
  IrModule opt = unopt;
  OptStats st = optimize_ir(opt, types, diags);
  AWL_CHECK(!diags.has_errors());
  AWL_CHECK(st.loads_forwarded > 0u);
  AWL_CHECK(st.branches_folded > 0u);
  AWL_CHECK(st.arc_null_ops_removed > 0u);

  // Differential equivalence check: exact return value + zero leaks + fewer/equal ARC ops
  InterpResult r_unopt = interpret_ir(unopt, types, "awl_fn_runWork", {20});
  InterpResult r_opt = interpret_ir(opt, types, "awl_fn_runWork", {20});
  AWL_CHECK(r_unopt.ok());
  AWL_CHECK(r_opt.ok());
  AWL_CHECK_EQ(r_unopt.int_result, 210 + 14 + 100);
  AWL_CHECK_EQ(r_opt.int_result, r_unopt.int_result);
  AWL_CHECK_EQ(r_unopt.live_objects, 0u);
  AWL_CHECK_EQ(r_opt.live_objects, 0u);
  AWL_CHECK(r_opt.release_ops <= r_unopt.release_ops);
}

AWL_TEST(optimizer_contracts_redundant_intrablock_retain_release_pair) {
  StringInterner interner;
  TypeRegistry types(interner);
  DiagnosticEngine diags;

  TypeInfo ci;
  ci.kind = TypeKind::Class;
  ci.name = interner.intern("Obj");
  ci.size = 8;
  ci.align = 8;
  ci.instance_size = 24;
  ci.instance_align = 8;
  ci.fields.push_back(FieldLayout{interner.intern("x"), types.i64_ty(), 16, true, false});
  TypeId obj_ty = types.register_nominal(ci);

  IrModule ir;
  ir.class_types.push_back(obj_ty);
  IrFunction fn;
  fn.name = "read_pair";
  fn.link_name = "read_pair";
  fn.return_type = types.i64_ty();
  fn.params.push_back(IrParam{"o", obj_ty, OwnershipMod::Borrow});
  BlockId bb = fn.new_block("entry");
  ValueId p = fn.new_value(obj_ty);
  ValueId fp = fn.new_value(types.i64_ty());
  ValueId ld = fn.new_value(types.i64_ty());

  IrInst i0; i0.op = IrOp::Param; i0.result = p; i0.type = obj_ty; i0.aux_index = 0;
  IrInst i1; i1.op = IrOp::Retain; i1.type = obj_ty; i1.operands = {p};
  IrInst i2; i2.op = IrOp::ClassFieldPtr; i2.result = fp; i2.type = types.i64_ty(); i2.aux_index = 0; i2.operands = {p};
  IrInst i3; i3.op = IrOp::Load; i3.result = ld; i3.type = types.i64_ty(); i3.operands = {fp};
  IrInst i4; i4.op = IrOp::Release; i4.type = obj_ty; i4.operands = {p};
  IrInst i5; i5.op = IrOp::Ret; i5.type = types.i64_ty(); i5.operands = {ld};
  fn.blocks[bb].insts = {i0, i1, i2, i3, i4, i5};
  ir.functions.push_back(std::move(fn));

  AWL_CHECK(verify_ir(ir, types, diags));
  OptStats st = optimize_ir(ir, types, diags);
  AWL_CHECK(!diags.has_errors());
  AWL_CHECK_EQ(st.arc_pairs_contracted, 1u);
}

AWL_TEST(differential_interpreter_preserves_overflow_trap_after_optimization) {
  SourceManager sm;
  StringInterner interner;
  DiagnosticEngine diags;
  TypeRegistry types(interner);

  auto id = sm.add_buffer("trap.awl",
                          "func boom() -> Int64 { return 9223372036854775807 + 1 }\n");
  Lexer lex(sm, *id, interner, diags);
  Parser parser(sm, *id, lex.lex_all(), interner, diags);
  ModuleAst mod = parser.parse_module();
  Sema sema(mod, interner, types, diags);
  SemaResult sres = sema.analyze();

  IrModule unopt = lower_to_ir(mod, sres, interner, types, diags);
  IrModule opt = unopt;
  optimize_ir(opt, types, diags);

  InterpResult r1 = interpret_ir(unopt, types, "awl_fn_boom");
  InterpResult r2 = interpret_ir(opt, types, "awl_fn_boom");
  AWL_CHECK(r1.trap == TrapKind::Overflow);
  AWL_CHECK(r2.trap == TrapKind::Overflow);
}

int main() { return awl::test::run_all_tests(); }
