#include "AwlIR.h"

#include <unordered_map>

namespace awl {

namespace {

const char *op_name(IrOp op) {
  switch (op) {
    case IrOp::ConstInt: return "const_int";
    case IrOp::ConstFloat: return "const_float";
    case IrOp::ConstBool: return "const_bool";
    case IrOp::ConstString: return "const_str";
    case IrOp::Param: return "param";
    case IrOp::Alloca: return "alloc_stack";
    case IrOp::Load: return "load";
    case IrOp::Store: return "store";
    case IrOp::FieldPtr: return "field_ptr";
    case IrOp::AddChecked: return "add_checked";
    case IrOp::SubChecked: return "sub_checked";
    case IrOp::MulChecked: return "mul_checked";
    case IrOp::DivChecked: return "div_checked";
    case IrOp::RemChecked: return "rem_checked";
    case IrOp::AddWrap: return "add_wrap";
    case IrOp::SubWrap: return "sub_wrap";
    case IrOp::MulWrap: return "mul_wrap";
    case IrOp::FAdd: return "fadd";
    case IrOp::FSub: return "fsub";
    case IrOp::FMul: return "fmul";
    case IrOp::FDiv: return "fdiv";
    case IrOp::Neg: return "neg";
    case IrOp::LogNot: return "log_not";
    case IrOp::BitNot: return "bit_not";
    case IrOp::BitAnd: return "and";
    case IrOp::BitOr: return "or";
    case IrOp::BitXor: return "xor";
    case IrOp::Shl: return "shl";
    case IrOp::Shr: return "shr";
    case IrOp::CmpEq: return "cmp_eq";
    case IrOp::CmpNe: return "cmp_ne";
    case IrOp::CmpLt: return "cmp_lt";
    case IrOp::CmpLe: return "cmp_le";
    case IrOp::CmpGt: return "cmp_gt";
    case IrOp::CmpGe: return "cmp_ge";
    case IrOp::Cast: return "cast";
    case IrOp::MoveVal: return "move_val";
    case IrOp::BorrowBegin: return "borrow_begin";
    case IrOp::BorrowEnd: return "borrow_end";
    case IrOp::Drop: return "drop";
    case IrOp::Retain: return "retain";
    case IrOp::Release: return "release";
    case IrOp::StructInit: return "struct_init";
    case IrOp::StructExtract: return "struct_extract";
    case IrOp::CallDirect: return "call_direct";
    case IrOp::CallExtern: return "call_extern";
    case IrOp::PrintInt: return "print_int";
    case IrOp::PrintFloat: return "print_float";
    case IrOp::PrintStr: return "print_str";
    case IrOp::StringPtr: return "string_ptr";
    case IrOp::ContractReq: return "contract_req";
    case IrOp::ContractEns: return "contract_ens";
    case IrOp::AssertCheck: return "assert_check";
    case IrOp::AssumeAxiom: return "assume_axiom";
    case IrOp::Ret: return "ret";
    case IrOp::Br: return "br";
    case IrOp::CondBr: return "cond_br";
    case IrOp::Unreachable: return "unreachable";
  }
  return "unknown";
}

class IrLowerer {
 public:
  IrLowerer(const ModuleAst &mod, const SemaResult &sema,
            const StringInterner &interner, const TypeRegistry &types)
      : mod_(mod), sema_(sema), interner_(interner), types_(types) {}

  IrModule run() {
    IrModule out;
    out.string_literals = mod_.string_literals;
    for (DeclId did : mod_.top_level) {
      const Decl &d = mod_.decls[did];
      if (d.kind == DeclKind::Struct) {
        auto it = sema_.named_types.find(d.name);
        if (it != sema_.named_types.end()) out.struct_types.push_back(it->second);
      }
      if (d.kind == DeclKind::Func) {
        out.functions.push_back(lower_func(did, d));
      }
    }
    return out;
  }

 private:
  struct LocalSlot {
    ValueId addr = kInvalidValue;
    TypeId type = kInvalidTypeId;
    bool is_inout_param = false;
  };

  struct LoopTargets {
    BlockId header = kInvalidBlock;
    BlockId exit = kInvalidBlock;
  };

  IrBlock &cur_block() { return fn_->blocks[cur_bb_]; }

  bool cur_terminated() const {
    const auto &insts = fn_->blocks[cur_bb_].insts;
    return !insts.empty() && is_terminator(insts.back().op);
  }

  void emit(IrInst inst) {
    if (!cur_terminated()) cur_block().insts.push_back(std::move(inst));
  }

  void push_scope() { scopes_.emplace_back(); }
  void pop_scope() {
    if (!scopes_.empty()) scopes_.pop_back();
  }

  const LocalSlot *lookup_local(SymbolId name) const {
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
      auto f = it->find(name);
      if (f != it->end()) return &f->second;
    }
    return nullptr;
  }

  IrFunction lower_func(DeclId did, const Decl &d) {
    IrFunction fn;
    const FuncSig &sig = sema_.func_sigs.at(did);
    fn.name = std::string(interner_.str(d.name));
    fn.link_name = sig.link_name;
    fn.flags = d.flags;
    fn.is_extern = has_flag(d.flags, DeclFlags::Extern) || d.body == kInvalidStmt;
    fn.is_verified = has_flag(d.flags, DeclFlags::Verified);
    fn.return_type = sig.return_type;
    fn.span = d.span;
    for (size_t i = 0; i < sig.param_types.size(); ++i) {
      fn.params.push_back(IrParam{std::string(interner_.str(sig.param_names[i])),
                                  sig.param_types[i], sig.param_ownership[i]});
    }
    if (fn.is_extern) return fn;

    fn_ = &fn;
    scopes_.clear();
    loops_.clear();
    cur_bb_ = fn.new_block("entry");
    push_scope();

    for (size_t i = 0; i < sig.param_types.size(); ++i) {
      ValueId pval = fn.new_value(sig.param_types[i]);
      IrInst pi;
      pi.op = IrOp::Param;
      pi.result = pval;
      pi.type = sig.param_types[i];
      pi.aux_index = static_cast<uint32_t>(i);
      pi.span = d.params[i].span;
      emit(std::move(pi));

      if (sig.param_ownership[i] == OwnershipMod::Inout) {
        // Inout parameter is already a pointer to caller storage.
        scopes_.back()[sig.param_names[i]] = LocalSlot{pval, sig.param_types[i], true};
      } else {
        ValueId slot = fn.new_value(sig.param_types[i]);
        IrInst alloc;
        alloc.op = IrOp::Alloca;
        alloc.result = slot;
        alloc.type = sig.param_types[i];
        alloc.span = d.params[i].span;
        emit(std::move(alloc));

        IrInst st;
        st.op = IrOp::Store;
        st.type = sig.param_types[i];
        st.operands = {slot, pval};
        st.span = d.params[i].span;
        emit(std::move(st));

        scopes_.back()[sig.param_names[i]] = LocalSlot{slot, sig.param_types[i], false};
      }
    }

    for (ExprId req : d.requires_clauses) {
      ValueId cv = lower_expr(req);
      if (cv != kInvalidValue) {
        IrInst ci;
        ci.op = IrOp::ContractReq;
        ci.type = types_.bool_ty();
        ci.operands = {cv};
        ci.span = mod_.exprs[req].span;
        emit(std::move(ci));
      }
    }

    lower_stmt(d.body);

    if (!cur_terminated()) {
      if (fn.return_type == types_.void_ty()) {
        IrInst r;
        r.op = IrOp::Ret;
        r.type = types_.void_ty();
        r.span = d.span;
        emit(std::move(r));
      } else {
        IrInst u;
        u.op = IrOp::Unreachable;
        u.type = types_.void_ty();
        u.span = d.span;
        emit(std::move(u));
      }
    }

    pop_scope();
    fn_ = nullptr;
    return fn;
  }

  ValueId lower_lvalue_addr(ExprId eid) {
    const Expr &e = mod_.exprs[eid];
    if (e.kind == ExprKind::Ident) {
      const LocalSlot *slot = lookup_local(e.ident);
      return slot ? slot->addr : kInvalidValue;
    }
    if (e.kind == ExprKind::Member) {
      ValueId base_addr = lower_lvalue_addr(e.lhs);
      auto fit = sema_.member_field_idx.find(eid);
      if (base_addr == kInvalidValue || fit == sema_.member_field_idx.end()) {
        return kInvalidValue;
      }
      TypeId fty = sema_.expr_types[eid];
      ValueId res = fn_->new_value(fty);
      IrInst fp;
      fp.op = IrOp::FieldPtr;
      fp.result = res;
      fp.type = fty;
      fp.aux_index = fit->second;
      fp.operands = {base_addr};
      fp.span = e.span;
      emit(std::move(fp));
      return res;
    }
    return kInvalidValue;
  }

  void lower_stmt(StmtId sid) {
    if (sid == kInvalidStmt || cur_terminated()) return;
    const Stmt &s = mod_.stmts[sid];

    switch (s.kind) {
      case StmtKind::Block:
        push_scope();
        for (StmtId child : s.stmts) {
          lower_stmt(child);
          if (cur_terminated()) break;
        }
        pop_scope();
        break;
      case StmtKind::VarDecl: {
        TypeId ty = sema_.stmt_var_types[sid];
        ValueId slot = fn_->new_value(ty);
        IrInst alloc;
        alloc.op = IrOp::Alloca;
        alloc.result = slot;
        alloc.type = ty;
        alloc.span = s.span;
        emit(std::move(alloc));
        if (s.init_expr != kInvalidExpr) {
          ValueId init_v = lower_expr(s.init_expr);
          if (init_v != kInvalidValue) {
            IrInst st;
            st.op = IrOp::Store;
            st.type = ty;
            st.operands = {slot, init_v};
            st.span = s.span;
            emit(std::move(st));
          }
        }
        scopes_.back()[s.var_name] = LocalSlot{slot, ty, false};
        break;
      }
      case StmtKind::If: {
        ValueId cond_v = lower_expr(s.cond);
        BlockId then_bb = fn_->new_block("if_then");
        BlockId else_bb = (s.else_body != kInvalidStmt) ? fn_->new_block("if_else") : kInvalidBlock;
        BlockId merge_bb = fn_->new_block("if_merge");

        IrInst cbr;
        cbr.op = IrOp::CondBr;
        cbr.type = types_.void_ty();
        cbr.operands = {cond_v};
        cbr.target_bb = then_bb;
        cbr.else_bb = (else_bb != kInvalidBlock) ? else_bb : merge_bb;
        cbr.span = s.span;
        emit(std::move(cbr));

        cur_bb_ = then_bb;
        lower_stmt(s.then_body);
        if (!cur_terminated()) {
          IrInst br;
          br.op = IrOp::Br;
          br.type = types_.void_ty();
          br.target_bb = merge_bb;
          br.span = s.span;
          emit(std::move(br));
        }

        if (else_bb != kInvalidBlock) {
          cur_bb_ = else_bb;
          lower_stmt(s.else_body);
          if (!cur_terminated()) {
            IrInst br;
            br.op = IrOp::Br;
            br.type = types_.void_ty();
            br.target_bb = merge_bb;
            br.span = s.span;
            emit(std::move(br));
          }
        }
        cur_bb_ = merge_bb;
        break;
      }
      case StmtKind::While: {
        BlockId header_bb = fn_->new_block("while_hdr");
        BlockId body_bb = fn_->new_block("while_body");
        BlockId exit_bb = fn_->new_block("while_exit");

        IrInst enter;
        enter.op = IrOp::Br;
        enter.type = types_.void_ty();
        enter.target_bb = header_bb;
        enter.span = s.span;
        emit(std::move(enter));

        cur_bb_ = header_bb;
        ValueId cond_v = lower_expr(s.cond);
        IrInst cbr;
        cbr.op = IrOp::CondBr;
        cbr.type = types_.void_ty();
        cbr.operands = {cond_v};
        cbr.target_bb = body_bb;
        cbr.else_bb = exit_bb;
        cbr.span = s.span;
        emit(std::move(cbr));

        loops_.push_back(LoopTargets{header_bb, exit_bb});
        cur_bb_ = body_bb;
        lower_stmt(s.then_body);
        if (!cur_terminated()) {
          IrInst back;
          back.op = IrOp::Br;
          back.type = types_.void_ty();
          back.target_bb = header_bb;
          back.span = s.span;
          emit(std::move(back));
        }
        loops_.pop_back();
        cur_bb_ = exit_bb;
        break;
      }
      case StmtKind::Break: {
        if (!loops_.empty()) {
          IrInst br;
          br.op = IrOp::Br;
          br.type = types_.void_ty();
          br.target_bb = loops_.back().exit;
          br.span = s.span;
          emit(std::move(br));
        }
        break;
      }
      case StmtKind::Continue: {
        if (!loops_.empty()) {
          IrInst br;
          br.op = IrOp::Br;
          br.type = types_.void_ty();
          br.target_bb = loops_.back().header;
          br.span = s.span;
          emit(std::move(br));
        }
        break;
      }
      case StmtKind::Return: {
        IrInst ret;
        ret.op = IrOp::Ret;
        ret.type = fn_->return_type;
        ret.span = s.span;
        if (s.value != kInvalidExpr) {
          ValueId rv = lower_expr(s.value);
          if (rv != kInvalidValue) ret.operands.push_back(rv);
        }
        emit(std::move(ret));
        break;
      }
      case StmtKind::Assign: {
        ValueId addr = lower_lvalue_addr(s.target);
        TypeId ty = sema_.expr_types[s.target];
        ValueId rhs = lower_expr(s.value);
        if (addr == kInvalidValue || rhs == kInvalidValue) break;
        ValueId store_val = rhs;
        if (s.assign_op != AssignOp::Assign) {
          ValueId cur = fn_->new_value(ty);
          IrInst ld;
          ld.op = IrOp::Load;
          ld.result = cur;
          ld.type = ty;
          ld.operands = {addr};
          ld.span = s.span;
          emit(std::move(ld));

          IrOp bop = IrOp::AddChecked;
          bool is_flt = types_.is_float(ty);
          switch (s.assign_op) {
            case AssignOp::AddAssign: bop = is_flt ? IrOp::FAdd : IrOp::AddChecked; break;
            case AssignOp::SubAssign: bop = is_flt ? IrOp::FSub : IrOp::SubChecked; break;
            case AssignOp::MulAssign: bop = is_flt ? IrOp::FMul : IrOp::MulChecked; break;
            case AssignOp::DivAssign: bop = is_flt ? IrOp::FDiv : IrOp::DivChecked; break;
            case AssignOp::RemAssign: bop = IrOp::RemChecked; break;
            case AssignOp::BitAndAssign: bop = IrOp::BitAnd; break;
            case AssignOp::BitOrAssign: bop = IrOp::BitOr; break;
            case AssignOp::BitXorAssign: bop = IrOp::BitXor; break;
            case AssignOp::ShlAssign: bop = IrOp::Shl; break;
            case AssignOp::ShrAssign: bop = IrOp::Shr; break;
            default: break;
          }
          store_val = fn_->new_value(ty);
          IrInst opi;
          opi.op = bop;
          opi.result = store_val;
          opi.type = ty;
          opi.operands = {cur, rhs};
          opi.span = s.span;
          emit(std::move(opi));
        }
        IrInst st;
        st.op = IrOp::Store;
        st.type = ty;
        st.operands = {addr, store_val};
        st.span = s.span;
        emit(std::move(st));
        break;
      }
      case StmtKind::Unsafe:
        lower_stmt(s.then_body);
        break;
      case StmtKind::Assert:
      case StmtKind::Assume: {
        ValueId cv = lower_expr(s.cond);
        IrInst ai;
        ai.op = (s.kind == StmtKind::Assume) ? IrOp::AssumeAxiom : IrOp::AssertCheck;
        ai.type = types_.bool_ty();
        ai.operands = {cv};
        ai.span = s.span;
        emit(std::move(ai));
        break;
      }
      case StmtKind::Expr:
        lower_expr(s.value);
        break;
      case StmtKind::Defer:
      case StmtKind::Throw:
        break;
    }
  }

  ValueId lower_expr(ExprId eid) {
    if (eid == kInvalidExpr) return kInvalidValue;
    const Expr &e = mod_.exprs[eid];
    TypeId ty = sema_.expr_types[eid];

    switch (e.kind) {
      case ExprKind::IntLit: {
        ValueId r = fn_->new_value(ty);
        IrInst i;
        i.op = IrOp::ConstInt;
        i.result = r;
        i.type = ty;
        i.int_imm = e.int_value;
        i.span = e.span;
        emit(std::move(i));
        return r;
      }
      case ExprKind::FloatLit: {
        ValueId r = fn_->new_value(ty);
        IrInst i;
        i.op = IrOp::ConstFloat;
        i.result = r;
        i.type = ty;
        i.float_imm = e.float_value;
        i.span = e.span;
        emit(std::move(i));
        return r;
      }
      case ExprKind::BoolLit: {
        ValueId r = fn_->new_value(ty);
        IrInst i;
        i.op = IrOp::ConstBool;
        i.result = r;
        i.type = ty;
        i.bool_imm = e.bool_value;
        i.span = e.span;
        emit(std::move(i));
        return r;
      }
      case ExprKind::StringLit: {
        ValueId r = fn_->new_value(ty);
        IrInst i;
        i.op = IrOp::ConstString;
        i.result = r;
        i.type = ty;
        i.aux_index = e.string_index;
        i.span = e.span;
        emit(std::move(i));
        return r;
      }
      case ExprKind::Ident: {
        const LocalSlot *slot = lookup_local(e.ident);
        if (!slot) return kInvalidValue;
        ValueId r = fn_->new_value(ty);
        IrInst ld;
        ld.op = IrOp::Load;
        ld.result = r;
        ld.type = ty;
        ld.operands = {slot->addr};
        ld.span = e.span;
        emit(std::move(ld));
        return r;
      }
      case ExprKind::Unary: {
        if (e.unary_op == UnaryOp::Move) {
          ValueId v = lower_expr(e.lhs);
          ValueId r = fn_->new_value(ty);
          IrInst mv;
          mv.op = IrOp::MoveVal;
          mv.result = r;
          mv.type = ty;
          mv.operands = {v};
          mv.span = e.span;
          emit(std::move(mv));
          return r;
        }
        if (e.unary_op == UnaryOp::Borrow || e.unary_op == UnaryOp::Inout) {
          return lower_expr(e.lhs);
        }
        // Negated integer literal directly as signed two's complement constant
        if (e.unary_op == UnaryOp::Neg && mod_.exprs[e.lhs].kind == ExprKind::IntLit &&
            types_.is_signed_int(ty)) {
          ValueId r = fn_->new_value(ty);
          IrInst ci;
          ci.op = IrOp::ConstInt;
          ci.result = r;
          ci.type = ty;
          ci.int_imm = static_cast<uint64_t>(-static_cast<int64_t>(mod_.exprs[e.lhs].int_value));
          ci.span = e.span;
          emit(std::move(ci));
          return r;
        }
        ValueId v = lower_expr(e.lhs);
        ValueId r = fn_->new_value(ty);
        IrInst ui;
        ui.op = (e.unary_op == UnaryOp::Neg)      ? IrOp::Neg
                : (e.unary_op == UnaryOp::LogNot) ? IrOp::LogNot
                                                  : IrOp::BitNot;
        ui.result = r;
        ui.type = ty;
        ui.operands = {v};
        ui.span = e.span;
        emit(std::move(ui));
        return r;
      }
      case ExprKind::Binary: {
        if (e.binary_op == BinaryOp::LogAnd || e.binary_op == BinaryOp::LogOr) {
          // Short-circuit boolean evaluation using stack slot
          ValueId slot = fn_->new_value(types_.bool_ty());
          IrInst alloc;
          alloc.op = IrOp::Alloca;
          alloc.result = slot;
          alloc.type = types_.bool_ty();
          alloc.span = e.span;
          emit(std::move(alloc));

          ValueId lv = lower_expr(e.lhs);
          IrInst st0;
          st0.op = IrOp::Store;
          st0.type = types_.bool_ty();
          st0.operands = {slot, lv};
          st0.span = e.span;
          emit(std::move(st0));

          BlockId rhs_bb = fn_->new_block("sc_rhs");
          BlockId done_bb = fn_->new_block("sc_done");
          IrInst cbr;
          cbr.op = IrOp::CondBr;
          cbr.type = types_.void_ty();
          cbr.operands = {lv};
          cbr.target_bb = (e.binary_op == BinaryOp::LogAnd) ? rhs_bb : done_bb;
          cbr.else_bb = (e.binary_op == BinaryOp::LogAnd) ? done_bb : rhs_bb;
          cbr.span = e.span;
          emit(std::move(cbr));

          cur_bb_ = rhs_bb;
          ValueId rv = lower_expr(e.rhs);
          IrInst st1;
          st1.op = IrOp::Store;
          st1.type = types_.bool_ty();
          st1.operands = {slot, rv};
          st1.span = e.span;
          emit(std::move(st1));
          IrInst br;
          br.op = IrOp::Br;
          br.type = types_.void_ty();
          br.target_bb = done_bb;
          br.span = e.span;
          emit(std::move(br));

          cur_bb_ = done_bb;
          ValueId out = fn_->new_value(types_.bool_ty());
          IrInst ld;
          ld.op = IrOp::Load;
          ld.result = out;
          ld.type = types_.bool_ty();
          ld.operands = {slot};
          ld.span = e.span;
          emit(std::move(ld));
          return out;
        }

        ValueId lv = lower_expr(e.lhs);
        ValueId rv = lower_expr(e.rhs);
        TypeId op_ty = sema_.expr_types[e.lhs];
        bool is_flt = types_.is_float(op_ty);
        IrOp op = IrOp::AddChecked;
        switch (e.binary_op) {
          case BinaryOp::Add: op = is_flt ? IrOp::FAdd : IrOp::AddChecked; break;
          case BinaryOp::Sub: op = is_flt ? IrOp::FSub : IrOp::SubChecked; break;
          case BinaryOp::Mul: op = is_flt ? IrOp::FMul : IrOp::MulChecked; break;
          case BinaryOp::Div: op = is_flt ? IrOp::FDiv : IrOp::DivChecked; break;
          case BinaryOp::Rem: op = IrOp::RemChecked; break;
          case BinaryOp::AddWrap: op = IrOp::AddWrap; break;
          case BinaryOp::SubWrap: op = IrOp::SubWrap; break;
          case BinaryOp::MulWrap: op = IrOp::MulWrap; break;
          case BinaryOp::Eq: op = IrOp::CmpEq; break;
          case BinaryOp::Ne: op = IrOp::CmpNe; break;
          case BinaryOp::Lt: op = IrOp::CmpLt; break;
          case BinaryOp::Le: op = IrOp::CmpLe; break;
          case BinaryOp::Gt: op = IrOp::CmpGt; break;
          case BinaryOp::Ge: op = IrOp::CmpGe; break;
          case BinaryOp::BitAnd: op = IrOp::BitAnd; break;
          case BinaryOp::BitOr: op = IrOp::BitOr; break;
          case BinaryOp::BitXor: op = IrOp::BitXor; break;
          case BinaryOp::Shl: op = IrOp::Shl; break;
          case BinaryOp::Shr: op = IrOp::Shr; break;
          default: break;
        }
        ValueId r = fn_->new_value(ty);
        IrInst bi;
        bi.op = op;
        bi.result = r;
        bi.type = ty;
        bi.operands = {lv, rv};
        bi.span = e.span;
        emit(std::move(bi));
        return r;
      }
      case ExprKind::Member: {
        auto eit = sema_.enum_variant_tag.find(eid);
        if (eit != sema_.enum_variant_tag.end()) {
          ValueId r = fn_->new_value(ty);
          IrInst ci;
          ci.op = IrOp::ConstInt;
          ci.result = r;
          ci.type = ty;
          ci.int_imm = eit->second;
          ci.span = e.span;
          emit(std::move(ci));
          return r;
        }
        auto fit = sema_.member_field_idx.find(eid);
        if (fit == sema_.member_field_idx.end()) return kInvalidValue;
        ValueId base = lower_expr(e.lhs);
        ValueId r = fn_->new_value(ty);
        IrInst ex;
        ex.op = IrOp::StructExtract;
        ex.result = r;
        ex.type = ty;
        ex.aux_index = fit->second;
        ex.operands = {base};
        ex.span = e.span;
        emit(std::move(ex));
        return r;
      }
      case ExprKind::Cast: {
        ValueId src = lower_expr(e.lhs);
        ValueId r = fn_->new_value(ty);
        IrInst ci;
        ci.op = IrOp::Cast;
        ci.result = r;
        ci.type = ty;
        ci.operands = {src};
        ci.span = e.span;
        emit(std::move(ci));
        return r;
      }
      case ExprKind::Call: {
        auto cit = sema_.calls.find(eid);
        if (cit == sema_.calls.end()) return kInvalidValue;
        const ResolvedCall &rc = cit->second;
        if (rc.kind == CallTargetKind::PrimitiveCast) {
          ValueId src = lower_expr(rc.ordered_args[0]);
          ValueId r = fn_->new_value(ty);
          IrInst ci;
          ci.op = IrOp::Cast;
          ci.result = r;
          ci.type = ty;
          ci.operands = {src};
          ci.span = e.span;
          emit(std::move(ci));
          return r;
        }
        if (rc.kind == CallTargetKind::BuiltinCStr) {
          ValueId v = lower_expr(rc.ordered_args[0]);
          ValueId r = fn_->new_value(types_.raw_ptr_ty());
          IrInst sp;
          sp.op = IrOp::StringPtr;
          sp.result = r;
          sp.type = types_.raw_ptr_ty();
          sp.operands = {v};
          sp.span = e.span;
          emit(std::move(sp));
          return r;
        }
        if (rc.kind == CallTargetKind::BuiltinPrintInt ||
            rc.kind == CallTargetKind::BuiltinPrintFloat ||
            rc.kind == CallTargetKind::BuiltinPrintStr) {
          ValueId v = lower_expr(rc.ordered_args[0]);
          IrInst pi;
          pi.op = (rc.kind == CallTargetKind::BuiltinPrintInt)     ? IrOp::PrintInt
                  : (rc.kind == CallTargetKind::BuiltinPrintFloat) ? IrOp::PrintFloat
                                                                   : IrOp::PrintStr;
          pi.type = types_.void_ty();
          pi.operands = {v};
          pi.span = e.span;
          emit(std::move(pi));
          return kInvalidValue;
        }
        if (rc.kind == CallTargetKind::StructCtor) {
          std::vector<ValueId> vals;
          for (ExprId a : rc.ordered_args) vals.push_back(lower_expr(a));
          ValueId r = fn_->new_value(ty);
          IrInst si;
          si.op = IrOp::StructInit;
          si.result = r;
          si.type = ty;
          si.operands = std::move(vals);
          si.span = e.span;
          emit(std::move(si));
          return r;
        }
        if (rc.kind == CallTargetKind::Function) {
          const FuncSig &sig = sema_.func_sigs.at(rc.func_decl);
          std::vector<ValueId> args;
          for (size_t i = 0; i < rc.ordered_args.size(); ++i) {
            ExprId ae = rc.ordered_args[i];
            if (sig.param_ownership[i] == OwnershipMod::Inout) {
              ExprId target = ae;
              if (mod_.exprs[ae].kind == ExprKind::Unary &&
                  mod_.exprs[ae].unary_op == UnaryOp::Inout) {
                target = mod_.exprs[ae].lhs;
              }
              args.push_back(lower_lvalue_addr(target));
            } else {
              args.push_back(lower_expr(ae));
            }
          }
          ValueId r = (sig.return_type == types_.void_ty())
                          ? kInvalidValue
                          : fn_->new_value(sig.return_type);
          IrInst call;
          call.op = has_flag(sig.flags, DeclFlags::Extern) ? IrOp::CallExtern
                                                           : IrOp::CallDirect;
          call.result = r;
          call.type = sig.return_type;
          call.callee_name = sig.link_name;
          call.operands = std::move(args);
          call.span = e.span;
          emit(std::move(call));
          return r;
        }
        return kInvalidValue;
      }
      default:
        return kInvalidValue;
    }
  }

  const ModuleAst &mod_;
  const SemaResult &sema_;
  const StringInterner &interner_;
  const TypeRegistry &types_;
  IrFunction *fn_ = nullptr;
  BlockId cur_bb_ = 0;
  std::vector<std::unordered_map<SymbolId, LocalSlot>> scopes_;
  std::vector<LoopTargets> loops_;
};

}  // namespace

IrModule lower_to_ir(const ModuleAst &mod, const SemaResult &sema,
                     const StringInterner &interner, const TypeRegistry &types,
                     DiagnosticEngine & /*diags*/) {
  IrLowerer lowerer(mod, sema, interner, types);
  return lowerer.run();
}

bool verify_ir(const IrModule &ir, const TypeRegistry &types,
               DiagnosticEngine &diags) {
  bool ok = true;
  auto fail = [&](SourceSpan span, std::string msg) {
    diags.error("IR0001", span, std::move(msg));
    ok = false;
  };

  for (const IrFunction &fn : ir.functions) {
    if (fn.is_extern) continue;
    if (fn.blocks.empty()) {
      fail(fn.span, "IR function '" + fn.name + "' has no basic blocks");
      continue;
    }
    std::vector<uint8_t> def_count(fn.value_types.size(), 0);
    for (const IrBlock &bb : fn.blocks) {
      if (bb.insts.empty()) {
        fail(fn.span, "basic block '" + bb.name + "' in '" + fn.name + "' is empty");
        continue;
      }
      for (size_t idx = 0; idx < bb.insts.size(); ++idx) {
        const IrInst &inst = bb.insts[idx];
        bool is_last = (idx + 1 == bb.insts.size());
        if (is_terminator(inst.op) && !is_last) {
          fail(inst.span, "terminator mid-block in '" + fn.name + "::" + bb.name + "'");
        }
        if (is_last && !is_terminator(inst.op)) {
          fail(inst.span, "block '" + fn.name + "::" + bb.name + "' missing terminator");
        }
        if (inst.result != kInvalidValue) {
          if (inst.result >= fn.value_types.size()) {
            fail(inst.span, "IR instruction defines out-of-range ValueId");
          } else {
            ++def_count[inst.result];
            if (def_count[inst.result] > 1) {
              fail(inst.span, "SSA violation: value %" + std::to_string(inst.result) +
                                  " defined more than once in '" + fn.name + "'");
            }
          }
        }
        for (ValueId opv : inst.operands) {
          if (opv >= fn.value_types.size()) {
            fail(inst.span, "IR operand references invalid ValueId in '" + fn.name + "'");
          }
        }
        if (inst.op == IrOp::Br && inst.target_bb >= fn.blocks.size()) {
          fail(inst.span, "br targets invalid basic block in '" + fn.name + "'");
        }
        if (inst.op == IrOp::CondBr) {
          if (inst.operands.size() != 1 ||
              (inst.operands[0] < fn.value_types.size() &&
               fn.value_types[inst.operands[0]] != types.bool_ty())) {
            fail(inst.span, "cond_br requires a single Bool operand");
          }
          if (inst.target_bb >= fn.blocks.size() || inst.else_bb >= fn.blocks.size()) {
            fail(inst.span, "cond_br targets invalid basic block");
          }
        }
        if (inst.op == IrOp::Ret) {
          if (fn.return_type == types.void_ty() && !inst.operands.empty()) {
            fail(inst.span, "void function ret carries operand");
          }
          if (fn.return_type != types.void_ty() &&
              (inst.operands.size() != 1 ||
               (inst.operands[0] < fn.value_types.size() &&
                fn.value_types[inst.operands[0]] != fn.return_type))) {
            fail(inst.span, "ret operand type does not match function return type");
          }
        }
      }
    }
  }
  return ok;
}

void print_ir(const IrModule &ir, const TypeRegistry &types, std::ostream &os) {
  for (const IrFunction &fn : ir.functions) {
    if (fn.is_extern) os << "extern ";
    if (fn.is_verified) os << "verified ";
    os << "func @" << fn.link_name << "(";
    for (size_t i = 0; i < fn.params.size(); ++i) {
      if (i) os << ", ";
      os << fn.params[i].name << ": " << types.format_type(fn.params[i].type);
    }
    os << ") -> " << types.format_type(fn.return_type);
    if (fn.is_extern) {
      os << ";\n\n";
      continue;
    }
    os << " {\n";
    for (const IrBlock &bb : fn.blocks) {
      os << bb.name << ":\n";
      for (const IrInst &i : bb.insts) {
        os << "  ";
        if (i.result != kInvalidValue) {
          os << "%" << i.result << " : " << types.format_type(i.type) << " = ";
        }
        os << op_name(i.op);
        if (i.op == IrOp::ConstInt) os << " " << i.int_imm;
        else if (i.op == IrOp::ConstFloat) os << " " << i.float_imm;
        else if (i.op == IrOp::ConstBool) os << " " << (i.bool_imm ? "true" : "false");
        else if (i.op == IrOp::ConstString) os << " str#" << i.aux_index;
        else if (i.op == IrOp::Param) os << " #" << i.aux_index;
        else if (i.op == IrOp::CallDirect || i.op == IrOp::CallExtern) {
          os << " @" << i.callee_name;
        }
        for (size_t k = 0; k < i.operands.size(); ++k) {
          os << (k == 0 ? " " : ", ") << "%" << i.operands[k];
        }
        if (i.op == IrOp::StructExtract || i.op == IrOp::FieldPtr) {
          os << " field#" << i.aux_index;
        }
        if (i.op == IrOp::Br) os << " bb" << i.target_bb;
        if (i.op == IrOp::CondBr) os << " ? bb" << i.target_bb << " : bb" << i.else_bb;
        os << "\n";
      }
    }
    os << "}\n\n";
  }
}

}  // namespace awl
