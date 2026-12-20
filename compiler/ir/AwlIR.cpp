#include "AwlIR.h"

#include <unordered_map>
#include <utility>

namespace awl {

namespace {

const char *op_name(IrOp op) {
  switch (op) {
    case IrOp::ConstInt: return "const_int";
    case IrOp::ConstFloat: return "const_float";
    case IrOp::ConstBool: return "const_bool";
    case IrOp::ConstString: return "const_str";
    case IrOp::ConstNull: return "const_null";
    case IrOp::Param: return "param";
    case IrOp::Alloca: return "alloc_stack";
    case IrOp::Load: return "load";
    case IrOp::Store: return "store";
    case IrOp::FieldPtr: return "field_ptr";
    case IrOp::AllocObject: return "alloc_object";
    case IrOp::ClassFieldPtr: return "class_field_ptr";
    case IrOp::IsNotNull: return "is_not_null";
    case IrOp::WrapNiche: return "wrap_niche";
    case IrOp::UnwrapNiche: return "unwrap_niche";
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
    case IrOp::WeakStore: return "weak_store";
    case IrOp::WeakLoad: return "weak_load";
    case IrOp::WeakDestroy: return "weak_destroy";
    case IrOp::StructInit: return "struct_init";
    case IrOp::StructExtract: return "struct_extract";
    case IrOp::EnumInit: return "enum_init";
    case IrOp::EnumTag: return "enum_tag";
    case IrOp::EnumPayload: return "enum_payload";
    case IrOp::CallDirect: return "call_direct";
    case IrOp::CallExtern: return "call_extern";
    case IrOp::CallThrowing: return "call_throwing";
    case IrOp::CallVirtual: return "call_virtual";
    case IrOp::MakeClosure: return "make_closure";
    case IrOp::CallIndirect: return "call_indirect";
    case IrOp::PrintInt: return "print_int";
    case IrOp::PrintFloat: return "print_float";
    case IrOp::PrintStr: return "print_str";
    case IrOp::StringPtr: return "string_ptr";
    case IrOp::StringLen: return "string_len";
    case IrOp::StrConcat: return "str_concat";
    case IrOp::StrFromVal: return "str_from_val";
    case IrOp::StrEq: return "str_eq";
    case IrOp::ArrayNew: return "array_new";
    case IrOp::ArrayCount: return "array_count";
    case IrOp::ArrayPush: return "array_push";
    case IrOp::ArrayElemPtr: return "array_elem_ptr";
    case IrOp::ArrayPop: return "array_pop";
    case IrOp::TaskGroupNew: return "task_group_new";
    case IrOp::TaskGroupAdd: return "task_group_add";
    case IrOp::TaskGroupWait: return "task_group_wait";
    case IrOp::TaskGroupCancel: return "task_group_cancel";
    case IrOp::TaskGroupIsCancelled: return "task_group_is_cancelled";
    case IrOp::TaskRun: return "task_run";
    case IrOp::ContractReq: return "contract_req";
    case IrOp::ContractEns: return "contract_ens";
    case IrOp::AssertCheck: return "assert_check";
    case IrOp::AssertMainActor: return "assert_main_actor";
    case IrOp::AssumeAxiom: return "assume_axiom";
    case IrOp::Ret: return "ret";
    case IrOp::RetErr: return "ret_err";
    case IrOp::Br: return "br";
    case IrOp::CondBr: return "cond_br";
    case IrOp::Unreachable: return "unreachable";
  }
  return "unknown";
}

std::string objc_type_enc(const TypeRegistry &types, TypeId tid) {
  switch (types.info(tid).kind) {
    case TypeKind::Void: return "v";
    case TypeKind::Bool: return "B";
    case TypeKind::Int8: return "c";
    case TypeKind::UInt8: return "C";
    case TypeKind::Int16: return "s";
    case TypeKind::UInt16: return "S";
    case TypeKind::Int32: return "i";
    case TypeKind::UInt32: return "I";
    case TypeKind::Int64: return "q";
    case TypeKind::UInt64: return "Q";
    case TypeKind::Float32: return "f";
    case TypeKind::Float64: return "d";
    case TypeKind::Class:
    case TypeKind::ObjCId: return "@";
    case TypeKind::RawPtr: return "^v";
    default: return "q";
  }
}

class IrLowerer {
 public:
  IrLowerer(const ModuleAst &mod, const SemaResult &sema,
            const StringInterner &interner, const TypeRegistry &types)
      : mod_(mod), sema_(sema), interner_(interner), types_(types) {
    bind_top_sema();
  }

  IrModule run() {
    IrModule out;
    out.string_literals = mod_.string_literals;
    for (TypeId inst_tid : sema_.instantiated_structs) {
      out.struct_types.push_back(inst_tid);
    }
    for (TypeId env_tid : sema_.closure_env_types) {
      out.class_types.push_back(env_tid);
      out.functions.push_back(synthesize_class_deinit(env_tid, SourceSpan{}));
    }
    for (DeclId did : mod_.top_level) {
      const Decl &d = mod_.decls[did];
      if (d.kind == DeclKind::Struct && d.generic_params.empty()) {
        auto it = sema_.named_types.find(d.name);
        if (it != sema_.named_types.end()) {
          out.struct_types.push_back(it->second);
          for (DeclId mem_id : d.members) {
            if (mod_.decls[mem_id].kind == DeclKind::Func) {
              out.functions.push_back(lower_func(mem_id, mod_.decls[mem_id],
                                                 sema_.func_sigs.at(mem_id)));
            }
          }
        }
      } else if (d.kind == DeclKind::Class) {
        auto it = sema_.named_types.find(d.name);
        if (it != sema_.named_types.end()) {
          TypeId ctid = it->second;
          out.class_types.push_back(ctid);
          for (DeclId mem_id : d.members) {
            if (mod_.decls[mem_id].kind == DeclKind::Func) {
              out.functions.push_back(lower_func(mem_id, mod_.decls[mem_id],
                                                 sema_.func_sigs.at(mem_id)));
            }
          }
          if (has_flag(d.flags, DeclFlags::ImportedDecl)) {
            IrFunction decl_deinit;
            std::string cname = types_.format_type(ctid);
            decl_deinit.name = "deinit_" + cname;
            decl_deinit.link_name = "awl_deinit_" + cname;
            decl_deinit.is_extern = true;
            decl_deinit.return_type = types_.void_ty();
            decl_deinit.params.push_back(IrParam{"self", ctid, OwnershipMod::Borrow});
            out.functions.push_back(std::move(decl_deinit));
          } else {
            out.functions.push_back(synthesize_class_deinit(ctid, d.span));
            if (has_flag(d.flags, DeclFlags::ObjC)) {
              ObjcExportedClass oc;
              oc.class_type = ctid;
              oc.name = std::string(interner_.str(d.name));
              oc.superclass = "NSObject";
              if (!d.supertypes.empty()) {
                const TypeRef &st = mod_.types[d.supertypes[0]];
                if (st.kind == TypeRefKind::Named && st.name != kInvalidSymbolId) {
                  oc.superclass = std::string(interner_.str(st.name));
                }
              }
              const TypeInfo &cti = types_.info(ctid);
              uint32_t iv_off = 8;  // After NSObject 8-byte isa pointer
              uint32_t iv_max_align = 8;
              for (const FieldLayout &fl : cti.fields) {
                const TypeInfo &fti = types_.info(fl.type);
                uint32_t fa = std::max<uint32_t>(1u, fti.align);
                uint32_t fs = std::max<uint32_t>(1u, fti.size);
                iv_off = (iv_off + fa - 1u) / fa * fa;
                ObjcExportedIvar iv;
                iv.name = std::string(interner_.str(fl.name));
                iv.type_encoding = objc_type_enc(types_, fl.type);
                iv.offset = iv_off;
                iv.size = fs;
                iv.align = fa;
                oc.ivars.push_back(std::move(iv));
                iv_off += fs;
                iv_max_align = std::max(iv_max_align, fa);
              }
              oc.instance_start = 8;
              oc.instance_size = (iv_off + iv_max_align - 1u) / iv_max_align * iv_max_align;
              for (DeclId mem_id : d.members) {
                const Decl &mem = mod_.decls[mem_id];
                if (mem.kind != DeclKind::Func ||
                    has_flag(mem.flags, DeclFlags::Init) ||
                    has_flag(mem.flags, DeclFlags::Deinit)) {
                  continue;
                }
                const FuncSig &msig = sema_.func_sigs.at(mem_id);
                ObjcExportedMethod om;
                om.impl_link_name = msig.link_name;
                om.param_types = msig.param_types;
                om.return_type = msig.return_type;
                if (msig.param_types.empty()) {
                  om.selector = std::string(interner_.str(mem.name));
                } else {
                  om.selector = std::string(interner_.str(mem.name)) + ":";
                  for (size_t pi = 1; pi < msig.param_labels.size(); ++pi) {
                    std::string_view lbl = interner_.str(msig.param_labels[pi]);
                    if (lbl != "_") om.selector += std::string(lbl);
                    om.selector += ":";
                  }
                }
                om.type_encoding = objc_type_enc(types_, msig.return_type) + "@:";
                for (TypeId pt : msig.param_types) {
                  om.type_encoding += objc_type_enc(types_, pt);
                }
                oc.methods.push_back(std::move(om));
              }
              out.objc_classes.push_back(std::move(oc));
            }
          }
        }
      } else if (d.kind == DeclKind::Enum) {
        auto it = sema_.named_types.find(d.name);
        if (it != sema_.named_types.end()) {
          out.enum_types.push_back(it->second);
          for (DeclId mem_id : d.members) {
            if (mod_.decls[mem_id].kind == DeclKind::Func) {
              out.functions.push_back(lower_func(mem_id, mod_.decls[mem_id],
                                                 sema_.func_sigs.at(mem_id)));
            }
          }
        }
      } else if (d.kind == DeclKind::Extension) {
        for (DeclId mem_id : d.members) {
          if (mod_.decls[mem_id].kind == DeclKind::Func &&
              sema_.func_sigs.count(mem_id)) {
            out.functions.push_back(lower_func(mem_id, mod_.decls[mem_id],
                                               sema_.func_sigs.at(mem_id)));
          }
        }
      } else if (d.kind == DeclKind::Func && d.generic_params.empty()) {
        out.functions.push_back(lower_func(did, d, sema_.func_sigs.at(did)));
      }
    }
    for (const GenericSpecialization &sp : sema_.specializations) {
      bind_spec_sema(sp);
      out.functions.push_back(
          lower_func(sp.template_decl, mod_.decls[sp.template_decl], sp.sig));
    }
    bind_top_sema();
    for (auto &ef : extra_functions_) {
      out.functions.push_back(std::move(ef));
    }
    extra_functions_.clear();
    return out;
  }

 private:
  struct LocalSlot {
    ValueId addr = kInvalidValue;
    TypeId type = kInvalidTypeId;
    bool is_inout_param = false;
    bool is_owned_arc = false;
    bool is_weak = false;
  };

  struct ScopeFrame {
    std::unordered_map<SymbolId, LocalSlot> locals;
    std::vector<LocalSlot> owned_arc_slots;
    std::vector<LocalSlot> weak_slots;
    std::vector<StmtId> defers;
  };

  struct LoopTargets {
    BlockId header = kInvalidBlock;
    BlockId exit = kInvalidBlock;
    size_t scope_depth = 0;
  };

  struct CatchTarget {
    BlockId catch_bb = kInvalidBlock;
    ValueId err_slot = kInvalidValue;
    TypeId err_type = kInvalidTypeId;
    size_t scope_depth = 0;
  };

  bool is_arc(TypeId ty) const { return types_.is_awl_refcounted(ty); }

  IrBlock &cur_block() { return fn_->blocks[cur_bb_]; }

  bool cur_terminated() const {
    const auto &insts = fn_->blocks[cur_bb_].insts;
    return !insts.empty() && is_terminator(insts.back().op);
  }

  void emit(IrInst inst) {
    if (!cur_terminated()) cur_block().insts.push_back(std::move(inst));
  }

  ValueId emit_const_null(TypeId ty, SourceSpan sp) {
    ValueId r = fn_->new_value(ty);
    IrInst cn;
    cn.op = IrOp::ConstNull;
    cn.result = r;
    cn.type = ty;
    cn.span = sp;
    emit(std::move(cn));
    return r;
  }

  void emit_retain(ValueId v, TypeId ty, SourceSpan sp) {
    if (!is_arc(ty) || v == kInvalidValue) return;
    IrInst r;
    r.op = IrOp::Retain;
    r.type = ty;
    r.operands = {v};
    r.span = sp;
    emit(std::move(r));
  }

  void emit_release(ValueId v, TypeId ty, SourceSpan sp) {
    if (!is_arc(ty) || v == kInvalidValue) return;
    IrInst r;
    r.op = IrOp::Release;
    r.type = ty;
    r.operands = {v};
    r.span = sp;
    emit(std::move(r));
  }

  void emit_weak_store(ValueId slot_addr, ValueId val, TypeId ty, SourceSpan sp) {
    if (slot_addr == kInvalidValue || val == kInvalidValue) return;
    IrInst ws;
    ws.op = IrOp::WeakStore;
    ws.type = ty;
    ws.operands = {slot_addr, val};
    ws.span = sp;
    emit(std::move(ws));
  }

  ValueId emit_weak_load(ValueId slot_addr, TypeId ty, SourceSpan sp) {
    ValueId r = fn_->new_value(ty);
    IrInst wl;
    wl.op = IrOp::WeakLoad;
    wl.result = r;
    wl.type = ty;
    wl.operands = {slot_addr};
    wl.span = sp;
    emit(std::move(wl));
    return r;
  }

  void emit_weak_destroy(ValueId slot_addr, TypeId ty, SourceSpan sp) {
    if (slot_addr == kInvalidValue) return;
    IrInst wd;
    wd.op = IrOp::WeakDestroy;
    wd.type = ty;
    wd.operands = {slot_addr};
    wd.span = sp;
    emit(std::move(wd));
  }

  bool is_weak_lvalue(ExprId eid) const {
    if (eid == kInvalidExpr) return false;
    const Expr &e = mod_.exprs[eid];
    if (e.kind == ExprKind::Ident) {
      const LocalSlot *slot = lookup_local(e.ident);
      return slot && slot->is_weak;
    }
    if (e.kind == ExprKind::Member) {
      auto fit = (*cur_member_field_idx_).find(eid);
      if (fit == (*cur_member_field_idx_).end()) return false;
      TypeId base_ty = (*cur_expr_types_)[e.lhs];
      if (types_.info(base_ty).kind != TypeKind::Class) return false;
      return types_.info(base_ty).fields[fit->second].is_weak;
    }
    return false;
  }

  ValueId coerce_niche(ValueId v, TypeId from_ty, TypeId to_ty, SourceSpan sp) {
    if (v == kInvalidValue || from_ty == to_ty || to_ty == kInvalidTypeId) {
      return v;
    }
    if (types_.info(to_ty).kind == TypeKind::Optional &&
        (types_.info(to_ty).inner == from_ty ||
         types_.is_subclass_of(from_ty, types_.info(to_ty).inner))) {
      ValueId r = fn_->new_value(to_ty);
      IrInst w;
      w.op = IrOp::WrapNiche;
      w.result = r;
      w.type = to_ty;
      w.operands = {v};
      w.span = sp;
      emit(std::move(w));
      return r;
    }
    return v;
  }

  void push_scope() { scopes_.emplace_back(); }

  void emit_scope_releases(size_t keep_depth, SourceSpan sp) {
    if (cur_terminated()) return;
    for (size_t i = scopes_.size(); i > keep_depth; --i) {
      // Execute registered defer blocks in LIFO order while local slots are still live.
      std::vector<StmtId> defers_copy = scopes_[i - 1].defers;
      for (auto dit = defers_copy.rbegin(); dit != defers_copy.rend(); ++dit) {
        if (cur_terminated()) break;
        lower_stmt(*dit);
      }
      if (cur_terminated()) break;
      const auto &wslots = scopes_[i - 1].weak_slots;
      for (auto it = wslots.rbegin(); it != wslots.rend(); ++it) {
        emit_weak_destroy(it->addr, it->type, sp);
      }
      const auto &slots = scopes_[i - 1].owned_arc_slots;
      for (auto it = slots.rbegin(); it != slots.rend(); ++it) {
        ValueId cur = fn_->new_value(it->type);
        IrInst ld;
        ld.op = IrOp::Load;
        ld.result = cur;
        ld.type = it->type;
        ld.operands = {it->addr};
        ld.span = sp;
        emit(std::move(ld));
        emit_release(cur, it->type, sp);
      }
    }
  }

  void pop_scope(SourceSpan sp) {
    if (scopes_.empty()) return;
    if (!cur_terminated()) {
      emit_scope_releases(scopes_.size() - 1, sp);
    }
    scopes_.pop_back();
  }

  void flush_stmt_temps(SourceSpan sp) {
    if (stmt_temps_.empty()) return;
    if (!cur_terminated()) {
      for (auto it = stmt_temps_.rbegin(); it != stmt_temps_.rend(); ++it) {
        emit_release(it->first, it->second, sp);
      }
    }
    stmt_temps_.clear();
  }

  const LocalSlot *lookup_local(SymbolId name) const {
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
      auto f = it->locals.find(name);
      if (f != it->locals.end()) return &f->second;
    }
    return nullptr;
  }

  IrFunction synthesize_class_deinit(TypeId ctid, SourceSpan sp) {
    const TypeInfo &ti = types_.info(ctid);
    std::string cname = types_.format_type(ctid);
    IrFunction fn;
    fn.name = "deinit_" + cname;
    fn.link_name = "awl_deinit_" + cname;
    fn.return_type = types_.void_ty();
    fn.span = sp;
    fn.params.push_back(IrParam{"self", ctid, OwnershipMod::Borrow});

    fn_ = &fn;
    cur_bb_ = fn.new_block("entry");

    ValueId self_v = fn.new_value(ctid);
    IrInst pi;
    pi.op = IrOp::Param;
    pi.result = self_v;
    pi.type = ctid;
    pi.aux_index = 0;
    pi.span = sp;
    emit(std::move(pi));

    // Run user-defined deinits from subclass up to root superclass while fields are live.
    for (TypeId cur_c = ctid; cur_c != kInvalidTypeId;
         cur_c = types_.info(cur_c).super_type) {
      auto user_it = sema_.deinits.find(cur_c);
      if (user_it != sema_.deinits.end()) {
        const FuncSig &dsig = sema_.func_sigs.at(user_it->second);
        IrInst call;
        call.op = IrOp::CallDirect;
        call.type = types_.void_ty();
        call.callee_name = dsig.link_name;
        call.operands = {self_v};
        call.span = sp;
        emit(std::move(call));
      }
    }

    // Release every strong refcounted field and unregister every weak field.
    for (uint32_t idx = 0; idx < ti.fields.size(); ++idx) {
      const FieldLayout &fl = ti.fields[idx];
      if (!fl.is_weak && !is_arc(fl.type)) continue;
      ValueId fp = fn.new_value(fl.type);
      IrInst gep;
      gep.op = IrOp::ClassFieldPtr;
      gep.result = fp;
      gep.type = fl.type;
      gep.aux_index = idx;
      gep.operands = {self_v};
      gep.span = sp;
      emit(std::move(gep));

      if (fl.is_weak) {
        emit_weak_destroy(fp, fl.type, sp);
        continue;
      }

      ValueId fv = fn.new_value(fl.type);
      IrInst ld;
      ld.op = IrOp::Load;
      ld.result = fv;
      ld.type = fl.type;
      ld.operands = {fp};
      ld.span = sp;
      emit(std::move(ld));

      emit_release(fv, fl.type, sp);
    }

    IrInst r;
    r.op = IrOp::Ret;
    r.type = types_.void_ty();
    r.span = sp;
    emit(std::move(r));

    fn_ = nullptr;
    return fn;
  }

  void bind_top_sema() {
    cur_expr_types_ = &sema_.expr_types;
    cur_stmt_var_types_ = &sema_.stmt_var_types;
    cur_calls_ = &sema_.calls;
    cur_member_field_idx_ = &sema_.member_field_idx;
    cur_enum_variant_tag_ = &sema_.enum_variant_tag;
    cur_switch_case_tags_ = &sema_.switch_case_tags;
    cur_stmt_tuple_types_ = &sema_.stmt_tuple_types;
    cur_closures_ = &sema_.closures;
    cur_fn_refs_ = &sema_.fn_refs;
  }

  void bind_spec_sema(const GenericSpecialization &sp) {
    cur_expr_types_ = &sp.expr_types;
    cur_stmt_var_types_ = &sp.stmt_var_types;
    cur_calls_ = &sp.calls;
    cur_member_field_idx_ = &sp.member_field_idx;
    cur_enum_variant_tag_ = &sp.enum_variant_tag;
    cur_switch_case_tags_ = &sp.switch_case_tags;
    cur_stmt_tuple_types_ = &sp.stmt_tuple_types;
    cur_closures_ = &sp.closures;
    cur_fn_refs_ = &sp.fn_refs;
  }

  IrFunction lower_func(DeclId /*did*/, const Decl &d, const FuncSig &sig) {
    IrFunction fn;
    fn.name = std::string(interner_.str(d.name));
    fn.link_name = sig.link_name;
    fn.flags = sig.flags;
    fn.is_extern = has_flag(d.flags, DeclFlags::Extern) ||
                   has_flag(d.flags, DeclFlags::ImportedDecl) ||
                   d.body == kInvalidStmt;
    fn.is_verified = has_flag(d.flags, DeclFlags::Verified);
    fn.can_throw = sig.can_throw;
    fn.error_type = sig.error_type;
    fn.return_type = sig.return_type;
    fn.span = d.span;

    bool has_self = (sig.owner_type != kInvalidTypeId);
    if (has_self) {
      fn.params.push_back(IrParam{"self", sig.owner_type, OwnershipMod::Borrow});
    }
    for (size_t i = 0; i < sig.param_types.size(); ++i) {
      fn.params.push_back(IrParam{std::string(interner_.str(sig.param_names[i])),
                                  sig.param_types[i], sig.param_ownership[i]});
    }
    if (fn.is_extern) return fn;

    fn_ = &fn;
    scopes_.clear();
    loops_.clear();
    catch_stack_.clear();
    stmt_temps_.clear();
    self_slot_ = LocalSlot{};
    cur_bb_ = fn.new_block("entry");
    push_scope();

    uint32_t arg_idx = 0;
    if (has_self) {
      ValueId pval = fn.new_value(sig.owner_type);
      IrInst pi;
      pi.op = IrOp::Param;
      pi.result = pval;
      pi.type = sig.owner_type;
      pi.aux_index = arg_idx++;
      pi.span = d.span;
      emit(std::move(pi));

      ValueId slot = fn.new_value(sig.owner_type);
      IrInst alloc;
      alloc.op = IrOp::Alloca;
      alloc.result = slot;
      alloc.type = sig.owner_type;
      alloc.span = d.span;
      emit(std::move(alloc));

      IrInst st;
      st.op = IrOp::Store;
      st.type = sig.owner_type;
      st.operands = {slot, pval};
      st.span = d.span;
      emit(std::move(st));

      self_slot_ = LocalSlot{slot, sig.owner_type, false, false};
    }

    for (size_t i = 0; i < sig.param_types.size(); ++i) {
      TypeId pty = sig.param_types[i];
      ValueId pval = fn.new_value(pty);
      IrInst pi;
      pi.op = IrOp::Param;
      pi.result = pval;
      pi.type = pty;
      pi.aux_index = arg_idx++;
      pi.span = d.params[i].span;
      emit(std::move(pi));

      if (sig.param_ownership[i] == OwnershipMod::Inout) {
        // Inout parameter is already a pointer to caller storage.
        scopes_.back().locals[sig.param_names[i]] =
            LocalSlot{pval, pty, true, false};
      } else {
        ValueId slot = fn.new_value(pty);
        IrInst alloc;
        alloc.op = IrOp::Alloca;
        alloc.result = slot;
        alloc.type = pty;
        alloc.span = d.params[i].span;
        emit(std::move(alloc));

        IrInst st;
        st.op = IrOp::Store;
        st.type = pty;
        st.operands = {slot, pval};
        st.span = d.params[i].span;
        emit(std::move(st));

        // Move ARC parameters transfer +1 ownership to callee; borrow and default
        // immutable ARC parameters use +0 guaranteed convention (zero retain/release).
        bool owned = (sig.param_ownership[i] == OwnershipMod::Move) && is_arc(pty);
        LocalSlot ls{slot, pty, false, owned};
        scopes_.back().locals[sig.param_names[i]] = ls;
        if (owned) scopes_.back().owned_arc_slots.push_back(ls);
      }
    }

    if (has_flag(sig.flags, DeclFlags::MainActor)) {
      IrInst ama;
      ama.op = IrOp::AssertMainActor;
      ama.type = types_.void_ty();
      ama.span = d.span;
      emit(std::move(ama));
    }

    for (ExprId req : d.requires_clauses) {
      ValueId cv = lower_expr(req);
      flush_stmt_temps(mod_.exprs[req].span);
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
        emit_scope_releases(0, d.span);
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

    scopes_.pop_back();
    fn_ = nullptr;
    return fn;
  }

  ValueId lower_lvalue_addr(ExprId eid) {
    const Expr &e = mod_.exprs[eid];
    if (e.kind == ExprKind::Ident) {
      const LocalSlot *slot = lookup_local(e.ident);
      return slot ? slot->addr : kInvalidValue;
    }
    if (e.kind == ExprKind::Self) {
      return self_slot_.addr;
    }
    if (e.kind == ExprKind::Member) {
      auto fit = (*cur_member_field_idx_).find(eid);
      if (fit == (*cur_member_field_idx_).end()) return kInvalidValue;
      TypeId base_ty = (*cur_expr_types_)[e.lhs];
      TypeId fty = (*cur_expr_types_)[eid];
      if (types_.info(base_ty).kind == TypeKind::Class) {
        ValueId obj = lower_expr(e.lhs);
        if (obj == kInvalidValue) return kInvalidValue;
        ValueId res = fn_->new_value(fty);
        IrInst fp;
        fp.op = IrOp::ClassFieldPtr;
        fp.result = res;
        fp.type = fty;
        fp.aux_index = fit->second;
        fp.operands = {obj};
        fp.span = e.span;
        emit(std::move(fp));
        return res;
      }
      ValueId base_addr = lower_lvalue_addr(e.lhs);
      if (base_addr == kInvalidValue) return kInvalidValue;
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
    if (e.kind == ExprKind::Index) {
      ValueId arr = lower_expr(e.lhs);
      ValueId idx = lower_expr(e.rhs);
      if (arr == kInvalidValue || idx == kInvalidValue) return kInvalidValue;
      TypeId elem_ty = (*cur_expr_types_)[eid];
      ValueId res = fn_->new_value(elem_ty);
      IrInst ep;
      ep.op = IrOp::ArrayElemPtr;
      ep.result = res;
      ep.type = elem_ty;
      ep.operands = {arr, idx};
      ep.span = e.span;
      emit(std::move(ep));
      return res;
    }
    return kInvalidValue;
  }

  // Produces a +1 owned value for ARC types (or normal value for non-ARC types).
  // Does NOT register in stmt_temps_ because the caller assumes ownership.
  ValueId lower_owned_expr(ExprId eid, TypeId target_ty) {
    if (eid == kInvalidExpr) return kInvalidValue;
    const Expr &e = mod_.exprs[eid];
    TypeId ety = (*cur_expr_types_)[eid];

    if (!is_arc(target_ty) && !is_arc(ety)) {
      return lower_expr(eid);
    }

    if (e.kind == ExprKind::NilLit) {
      return emit_const_null(target_ty, e.span);
    }

    // Explicit `move x` on a local owned ARC slot transfers +1 without retain/release!
    if (e.kind == ExprKind::Unary && e.unary_op == UnaryOp::Move) {
      const Expr &inner = mod_.exprs[e.lhs];
      if (inner.kind == ExprKind::Ident) {
        const LocalSlot *slot = lookup_local(inner.ident);
        if (slot && slot->is_owned_arc) {
          ValueId v = fn_->new_value(slot->type);
          IrInst ld;
          ld.op = IrOp::Load;
          ld.result = v;
          ld.type = slot->type;
          ld.operands = {slot->addr};
          ld.span = e.span;
          emit(std::move(ld));

          ValueId z = emit_const_null(slot->type, e.span);
          IrInst st;
          st.op = IrOp::Store;
          st.type = slot->type;
          st.operands = {slot->addr, z};
          st.span = e.span;
          emit(std::move(st));
          return coerce_niche(v, slot->type, target_ty, e.span);
        }
      }
      return lower_owned_expr(e.lhs, target_ty);
    }

    if (e.kind == ExprKind::Unary &&
        (e.unary_op == UnaryOp::Try || e.unary_op == UnaryOp::Await)) {
      return lower_owned_expr(e.lhs, target_ty);
    }

    // Call producing an ARC value already returns +1 owned.
    if (e.kind == ExprKind::Call) {
      ValueId v = lower_call_raw(e, eid);
      return coerce_niche(v, ety, target_ty, e.span);
    }

    // Weak load already atomically returns a +1 strong retained optional.
    if (is_weak_lvalue(eid)) {
      ValueId addr = lower_lvalue_addr(eid);
      if (addr == kInvalidValue) return emit_const_null(target_ty, e.span);
      ValueId v = emit_weak_load(addr, ety, e.span);
      return coerce_niche(v, ety, target_ty, e.span);
    }

    // Expressions whose lower_expr already yields a +1 temp registered in stmt_temps_
    if (e.kind == ExprKind::Ternary || e.kind == ExprKind::OptionalMember ||
        e.kind == ExprKind::ArrayLit || e.kind == ExprKind::Closure ||
        (e.kind == ExprKind::Binary && e.binary_op == BinaryOp::Coalesce)) {
      ValueId v = lower_expr(eid);
      if (!stmt_temps_.empty() && stmt_temps_.back().first == v) {
        stmt_temps_.pop_back();
      }
      return coerce_niche(v, ety, target_ty, e.span);
    }

    // Ident, Self, or Member: load borrowed pointer and retain +1.
    ValueId v = lower_expr(eid);
    emit_retain(v, ety, e.span);
    return coerce_niche(v, ety, target_ty, e.span);
  }


  // ---- Borrow-bind analysis for `if let` / `while let` ----------------------
  bool expr_uses(ExprId id, SymbolId sym) const {
    if (id == kInvalidExpr) return false;
    const Expr &e = mod_.exprs[id];
    if (e.kind == ExprKind::Ident && e.ident == sym) return true;
    if (expr_uses(e.lhs, sym) || expr_uses(e.rhs, sym)) return true;
    for (const auto &a : e.call_args) if (expr_uses(a.value, sym)) return true;
    for (ExprId el : e.elements) if (expr_uses(el, sym)) return true;
    return false;
  }

  bool stmt_uses(StmtId id, SymbolId sym) const {
    if (id == kInvalidStmt) return false;
    const Stmt &s = mod_.stmts[id];
    if (s.var_name == sym) return true;  // shadowing: be conservative
    if (expr_uses(s.cond, sym) || expr_uses(s.init_expr, sym) ||
        expr_uses(s.target, sym) || expr_uses(s.value, sym) ||
        expr_uses(s.decreases, sym)) return true;
    for (ExprId inv : s.invariants) if (expr_uses(inv, sym)) return true;
    if (stmt_uses(s.then_body, sym) || stmt_uses(s.else_body, sym)) return true;
    for (StmtId c : s.stmts) if (stmt_uses(c, sym)) return true;
    for (const auto &sc : s.switch_cases) {
      for (SymbolId b : sc.bindings) if (b == sym) return true;
      for (StmtId c : sc.body) if (stmt_uses(c, sym)) return true;
    }
    return false;
  }

  bool stmt_has_defer(StmtId id) const {
    if (id == kInvalidStmt) return false;
    const Stmt &s = mod_.stmts[id];
    if (s.kind == StmtKind::Defer) return true;
    if (stmt_has_defer(s.then_body) || stmt_has_defer(s.else_body)) return true;
    for (StmtId c : s.stmts) if (stmt_has_defer(c)) return true;
    for (const auto &sc : s.switch_cases)
      for (StmtId c : sc.body) if (stmt_has_defer(c)) return true;
    return false;
  }

  // Does any `inout root` / assignment to root appear in this statement tree?
  // `nested` is set when such a write occurs anywhere but a direct child slot
  // of the examined block (handled by the caller).
  bool expr_inouts(ExprId id, SymbolId root) const {
    if (id == kInvalidExpr) return false;
    const Expr &e = mod_.exprs[id];
    if (e.kind == ExprKind::Unary && e.unary_op == UnaryOp::Inout &&
        mod_.exprs[e.lhs].kind == ExprKind::Ident && mod_.exprs[e.lhs].ident == root)
      return true;
    if (expr_inouts(e.lhs, root) || expr_inouts(e.rhs, root)) return true;
    for (const auto &a : e.call_args) if (expr_inouts(a.value, root)) return true;
    for (ExprId el : e.elements) if (expr_inouts(el, root)) return true;
    return false;
  }

  bool stmt_writes_root(StmtId id, SymbolId root) const {
    if (id == kInvalidStmt) return false;
    const Stmt &s = mod_.stmts[id];
    if (s.kind == StmtKind::Assign && mod_.exprs[s.target].kind == ExprKind::Ident &&
        mod_.exprs[s.target].ident == root) return true;
    if (s.var_name == root) return true;  // shadowing
    if (expr_inouts(s.cond, root) || expr_inouts(s.init_expr, root) ||
        expr_inouts(s.value, root) || expr_inouts(s.target, root)) return true;
    if (stmt_writes_root(s.then_body, root) || stmt_writes_root(s.else_body, root)) return true;
    for (StmtId c : s.stmts) if (stmt_writes_root(c, root)) return true;
    for (const auto &sc : s.switch_cases)
      for (StmtId c : sc.body) if (stmt_writes_root(c, root)) return true;
    return false;
  }

  // True when `let var = <local ident>` may bind +0 (no retain/release):
  // the source slot is not written while `var` is still used.
  bool can_borrow_bind(ExprId init, StmtId body, SymbolId var) const {
    if (init == kInvalidExpr || body == kInvalidStmt) return false;
    const Expr &ie = mod_.exprs[init];
    if (ie.kind != ExprKind::Ident) return false;
    const LocalSlot *src = lookup_local(ie.ident);
    if (!src || src->is_inout_param || src->is_weak) return false;
    SymbolId root = ie.ident;
    if (root == var) return false;
    if (stmt_has_defer(body)) return false;
    const Stmt &b = mod_.stmts[body];
    if (b.kind != StmtKind::Block) return !stmt_writes_root(body, root);
    for (size_t i = 0; i < b.stmts.size(); ++i) {
      StmtId c = b.stmts[i];
      const Stmt &cs = mod_.stmts[c];
      bool direct_assign = cs.kind == StmtKind::Assign &&
                           mod_.exprs[cs.target].kind == ExprKind::Ident &&
                           mod_.exprs[cs.target].ident == root &&
                           !expr_inouts(cs.value, root);
      if (direct_assign) {
        // `var` may be read by the RHS (evaluated before the store) but never after.
        for (size_t j = i + 1; j < b.stmts.size(); ++j)
          if (stmt_uses(b.stmts[j], var)) return false;
      } else if (stmt_writes_root(c, root)) {
        return false;
      }
    }
    return true;
  }

  void emit_throw_value(ValueId err_v, TypeId err_ty, SourceSpan sp) {
    if (cur_terminated()) return;
    // Release any pending statement temporaries along the error path without
    // clearing stmt_temps_ for sibling normal paths.
    for (auto it = stmt_temps_.rbegin(); it != stmt_temps_.rend(); ++it) {
      emit_release(it->first, it->second, sp);
    }
    if (!catch_stack_.empty()) {
      const CatchTarget ct = catch_stack_.back();
      IrInst st;
      st.op = IrOp::Store;
      st.type = err_ty;
      st.operands = {ct.err_slot, err_v};
      st.span = sp;
      emit(std::move(st));

      emit_scope_releases(ct.scope_depth, sp);
      IrInst br;
      br.op = IrOp::Br;
      br.type = types_.void_ty();
      br.target_bb = ct.catch_bb;
      br.span = sp;
      emit(std::move(br));
    } else {
      emit_scope_releases(0, sp);
      IrInst re;
      re.op = IrOp::RetErr;
      re.type = err_ty;
      re.operands = {err_v};
      re.span = sp;
      emit(std::move(re));
    }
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
        pop_scope(s.span);
        break;
      case StmtKind::VarDecl: {
        if (!s.var_names.empty()) {
          ValueId tv = lower_expr(s.init_expr);
          auto tit = cur_stmt_tuple_types_->find(sid);
          if (tv != kInvalidValue && tit != cur_stmt_tuple_types_->end()) {
            for (size_t i = 0; i < s.var_names.size() && i < tit->second.size(); ++i) {
              if (interner_.str(s.var_names[i]) == "_") continue;
              TypeId et = tit->second[i];
              ValueId ev = fn_->new_value(et);
              IrInst ex;
              ex.op = IrOp::StructExtract;
              ex.result = ev;
              ex.type = et;
              ex.aux_index = static_cast<uint32_t>(i);
              ex.operands = {tv};
              ex.span = s.span;
              emit(std::move(ex));

              bool owned = is_arc(et);
              if (owned) emit_retain(ev, et, s.span);

              ValueId slot = fn_->new_value(et);
              IrInst alloc;
              alloc.op = IrOp::Alloca;
              alloc.result = slot;
              alloc.type = et;
              alloc.span = s.span;
              emit(std::move(alloc));

              IrInst st;
              st.op = IrOp::Store;
              st.type = et;
              st.operands = {slot, ev};
              st.span = s.span;
              emit(std::move(st));

              LocalSlot ls{slot, et, false, owned, false};
              scopes_.back().locals[s.var_names[i]] = ls;
              if (owned) scopes_.back().owned_arc_slots.push_back(ls);
            }
          }
          flush_stmt_temps(s.span);
          break;
        }
        TypeId ty = (*cur_stmt_var_types_)[sid];
        ValueId slot = fn_->new_value(ty);
        IrInst alloc;
        alloc.op = IrOp::Alloca;
        alloc.result = slot;
        alloc.type = ty;
        alloc.span = s.span;
        emit(std::move(alloc));

        bool is_weak = s.is_weak;
        bool owned_arc = !is_weak && is_arc(ty);
        if (is_weak) {
          ValueId z = emit_const_null(ty, s.span);
          IrInst st;
          st.op = IrOp::Store;
          st.type = ty;
          st.operands = {slot, z};
          st.span = s.span;
          emit(std::move(st));
          if (s.init_expr != kInvalidExpr) {
            TypeId init_ty = (*cur_expr_types_)[s.init_expr];
            ValueId iv = lower_expr(s.init_expr);
            iv = coerce_niche(iv, init_ty, ty, s.span);
            emit_weak_store(slot, iv, ty, s.span);
            flush_stmt_temps(s.span);
          }
          LocalSlot ls{slot, ty, false, false, true};
          scopes_.back().locals[s.var_name] = ls;
          scopes_.back().weak_slots.push_back(ls);
          break;
        }
        if (s.init_expr != kInvalidExpr) {
          TypeId init_ty = (*cur_expr_types_)[s.init_expr];
          ValueId init_v = owned_arc ? lower_owned_expr(s.init_expr, ty)
                                     : coerce_niche(lower_expr(s.init_expr), init_ty, ty, s.span);
          flush_stmt_temps(s.span);
          if (init_v != kInvalidValue) {
            IrInst st;
            st.op = IrOp::Store;
            st.type = ty;
            st.operands = {slot, init_v};
            st.span = s.span;
            emit(std::move(st));
          }
        } else if (owned_arc) {
          ValueId z = emit_const_null(ty, s.span);
          IrInst st;
          st.op = IrOp::Store;
          st.type = ty;
          st.operands = {slot, z};
          st.span = s.span;
          emit(std::move(st));
        }

        LocalSlot ls{slot, ty, false, owned_arc};
        scopes_.back().locals[s.var_name] = ls;
        if (owned_arc) scopes_.back().owned_arc_slots.push_back(ls);
        break;
      }
      case StmtKind::If: {
        if (s.var_name != kInvalidSymbolId) {
          TypeId opt_ty = (*cur_expr_types_)[s.init_expr];
          TypeId inner_ty = (*cur_stmt_var_types_)[sid];
          bool borrow_bind = is_arc(inner_ty) &&
                             can_borrow_bind(s.init_expr, s.then_body, s.var_name);
          ValueId opt_v = borrow_bind ? lower_expr(s.init_expr)
                                      : lower_owned_expr(s.init_expr, opt_ty);
          flush_stmt_temps(s.span);

          ValueId ok = fn_->new_value(types_.bool_ty());
          IrInst chk;
          chk.op = IrOp::IsNotNull;
          chk.result = ok;
          chk.type = types_.bool_ty();
          chk.operands = {opt_v};
          chk.span = s.span;
          emit(std::move(chk));

          BlockId then_bb = fn_->new_block("iflet_then");
          BlockId else_bb =
              (s.else_body != kInvalidStmt) ? fn_->new_block("iflet_else") : kInvalidBlock;
          BlockId merge_bb = fn_->new_block("iflet_merge");

          IrInst cbr;
          cbr.op = IrOp::CondBr;
          cbr.type = types_.void_ty();
          cbr.operands = {ok};
          cbr.target_bb = then_bb;
          cbr.else_bb = (else_bb != kInvalidBlock) ? else_bb : merge_bb;
          cbr.span = s.span;
          emit(std::move(cbr));

          cur_bb_ = then_bb;
          push_scope();
          ValueId slot = fn_->new_value(inner_ty);
          IrInst alloc;
          alloc.op = IrOp::Alloca;
          alloc.result = slot;
          alloc.type = inner_ty;
          alloc.span = s.span;
          emit(std::move(alloc));

          ValueId unwrapped = fn_->new_value(inner_ty);
          IrInst uw;
          uw.op = IrOp::UnwrapNiche;
          uw.result = unwrapped;
          uw.type = inner_ty;
          uw.operands = {opt_v};
          uw.span = s.span;
          emit(std::move(uw));

          IrInst st;
          st.op = IrOp::Store;
          st.type = inner_ty;
          st.operands = {slot, unwrapped};
          st.span = s.span;
          emit(std::move(st));

          bool owned = is_arc(inner_ty) && !borrow_bind;
          LocalSlot ls{slot, inner_ty, false, owned};
          scopes_.back().locals[s.var_name] = ls;
          if (owned) scopes_.back().owned_arc_slots.push_back(ls);

          lower_stmt(s.then_body);
          pop_scope(s.span);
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

        ValueId cond_v = lower_expr(s.cond);
        flush_stmt_temps(s.span);
        BlockId then_bb = fn_->new_block("if_then");
        BlockId else_bb =
            (s.else_body != kInvalidStmt) ? fn_->new_block("if_else") : kInvalidBlock;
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
      case StmtKind::Guard: {
        if (s.var_name != kInvalidSymbolId) {
          TypeId opt_ty = (*cur_expr_types_)[s.init_expr];
          TypeId inner_ty = (*cur_stmt_var_types_)[sid];
          bool owned = is_arc(inner_ty);
          ValueId opt_v = owned ? lower_owned_expr(s.init_expr, opt_ty)
                                : lower_expr(s.init_expr);
          flush_stmt_temps(s.span);

          ValueId ok = fn_->new_value(types_.bool_ty());
          IrInst chk;
          chk.op = IrOp::IsNotNull;
          chk.result = ok;
          chk.type = types_.bool_ty();
          chk.operands = {opt_v};
          chk.span = s.span;
          emit(std::move(chk));

          BlockId ok_bb = fn_->new_block("guard_ok");
          BlockId else_bb = fn_->new_block("guard_else");

          IrInst cbr;
          cbr.op = IrOp::CondBr;
          cbr.type = types_.void_ty();
          cbr.operands = {ok};
          cbr.target_bb = ok_bb;
          cbr.else_bb = else_bb;
          cbr.span = s.span;
          emit(std::move(cbr));

          cur_bb_ = else_bb;
          lower_stmt(s.else_body);
          if (!cur_terminated()) {
            IrInst u;
            u.op = IrOp::Unreachable;
            u.type = types_.void_ty();
            u.span = s.span;
            emit(std::move(u));
          }

          cur_bb_ = ok_bb;
          ValueId slot = fn_->new_value(inner_ty);
          IrInst alloc;
          alloc.op = IrOp::Alloca;
          alloc.result = slot;
          alloc.type = inner_ty;
          alloc.span = s.span;
          emit(std::move(alloc));

          ValueId unwrapped = fn_->new_value(inner_ty);
          IrInst uw;
          uw.op = IrOp::UnwrapNiche;
          uw.result = unwrapped;
          uw.type = inner_ty;
          uw.operands = {opt_v};
          uw.span = s.span;
          emit(std::move(uw));

          IrInst st;
          st.op = IrOp::Store;
          st.type = inner_ty;
          st.operands = {slot, unwrapped};
          st.span = s.span;
          emit(std::move(st));

          LocalSlot ls{slot, inner_ty, false, owned, false};
          scopes_.back().locals[s.var_name] = ls;
          if (owned) scopes_.back().owned_arc_slots.push_back(ls);
        } else {
          ValueId cv = lower_expr(s.cond);
          flush_stmt_temps(s.span);
          BlockId ok_bb = fn_->new_block("guard_ok");
          BlockId else_bb = fn_->new_block("guard_else");
          IrInst cbr;
          cbr.op = IrOp::CondBr;
          cbr.type = types_.void_ty();
          cbr.operands = {cv};
          cbr.target_bb = ok_bb;
          cbr.else_bb = else_bb;
          cbr.span = s.span;
          emit(std::move(cbr));

          cur_bb_ = else_bb;
          lower_stmt(s.else_body);
          if (!cur_terminated()) {
            IrInst u;
            u.op = IrOp::Unreachable;
            u.type = types_.void_ty();
            u.span = s.span;
            emit(std::move(u));
          }
          cur_bb_ = ok_bb;
        }
        break;
      }
      case StmtKind::RepeatWhile: {
        BlockId body_bb = fn_->new_block("repeat_body");
        BlockId cond_bb = fn_->new_block("repeat_cond");
        BlockId exit_bb = fn_->new_block("repeat_exit");

        IrInst br0;
        br0.op = IrOp::Br;
        br0.type = types_.void_ty();
        br0.target_bb = body_bb;
        br0.span = s.span;
        emit(std::move(br0));

        cur_bb_ = body_bb;
        loops_.push_back(LoopTargets{cond_bb, exit_bb, scopes_.size()});
        lower_stmt(s.then_body);
        loops_.pop_back();
        if (!cur_terminated()) {
          IrInst br1;
          br1.op = IrOp::Br;
          br1.type = types_.void_ty();
          br1.target_bb = cond_bb;
          br1.span = s.span;
          emit(std::move(br1));
        }

        cur_bb_ = cond_bb;
        ValueId cv = lower_expr(s.cond);
        flush_stmt_temps(s.span);
        IrInst cbr;
        cbr.op = IrOp::CondBr;
        cbr.type = types_.void_ty();
        cbr.operands = {cv};
        cbr.target_bb = body_bb;
        cbr.else_bb = exit_bb;
        cbr.span = s.span;
        emit(std::move(cbr));

        cur_bb_ = exit_bb;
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

        if (s.var_name != kInvalidSymbolId) {
          TypeId opt_ty = (*cur_expr_types_)[s.init_expr];
          TypeId inner_ty = (*cur_stmt_var_types_)[sid];

          bool borrow_bind = is_arc(inner_ty) &&
                             can_borrow_bind(s.init_expr, s.then_body, s.var_name);
          cur_bb_ = header_bb;
          ValueId opt_v = borrow_bind ? lower_expr(s.init_expr)
                                      : lower_owned_expr(s.init_expr, opt_ty);
          flush_stmt_temps(s.span);
          ValueId ok = fn_->new_value(types_.bool_ty());
          IrInst chk;
          chk.op = IrOp::IsNotNull;
          chk.result = ok;
          chk.type = types_.bool_ty();
          chk.operands = {opt_v};
          chk.span = s.span;
          emit(std::move(chk));

          IrInst cbr;
          cbr.op = IrOp::CondBr;
          cbr.type = types_.void_ty();
          cbr.operands = {ok};
          cbr.target_bb = body_bb;
          cbr.else_bb = exit_bb;
          cbr.span = s.span;
          emit(std::move(cbr));

          cur_bb_ = body_bb;
          size_t loop_depth = scopes_.size();
          push_scope();

          ValueId slot = fn_->new_value(inner_ty);
          IrInst alloc;
          alloc.op = IrOp::Alloca;
          alloc.result = slot;
          alloc.type = inner_ty;
          alloc.span = s.span;
          emit(std::move(alloc));

          ValueId unwrapped = fn_->new_value(inner_ty);
          IrInst uw;
          uw.op = IrOp::UnwrapNiche;
          uw.result = unwrapped;
          uw.type = inner_ty;
          uw.operands = {opt_v};
          uw.span = s.span;
          emit(std::move(uw));

          IrInst st;
          st.op = IrOp::Store;
          st.type = inner_ty;
          st.operands = {slot, unwrapped};
          st.span = s.span;
          emit(std::move(st));

          bool owned = is_arc(inner_ty) && !borrow_bind;
          LocalSlot ls{slot, inner_ty, false, owned};
          scopes_.back().locals[s.var_name] = ls;
          if (owned) scopes_.back().owned_arc_slots.push_back(ls);

          loops_.push_back(LoopTargets{header_bb, exit_bb, loop_depth});
          lower_stmt(s.then_body);
          loops_.pop_back();
          pop_scope(s.span);

          if (!cur_terminated()) {
            IrInst back;
            back.op = IrOp::Br;
            back.type = types_.void_ty();
            back.target_bb = header_bb;
            back.span = s.span;
            emit(std::move(back));
          }
          cur_bb_ = exit_bb;
          break;
        }

        cur_bb_ = header_bb;
        ValueId cond_v = lower_expr(s.cond);
        flush_stmt_temps(s.span);
        IrInst cbr;
        cbr.op = IrOp::CondBr;
        cbr.type = types_.void_ty();
        cbr.operands = {cond_v};
        cbr.target_bb = body_bb;
        cbr.else_bb = exit_bb;
        cbr.span = s.span;
        emit(std::move(cbr));

        loops_.push_back(LoopTargets{header_bb, exit_bb, scopes_.size()});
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
      case StmtKind::ForIn: {
        TypeId seq_ty = (*cur_expr_types_)[s.init_expr];
        if (types_.info(seq_ty).kind == TypeKind::Array) {
          TypeId elem_ty = (*cur_stmt_var_types_)[sid];
          push_scope();  // Outer scope keeps owned array alive across loop iterations.
          ValueId arr_v = lower_owned_expr(s.init_expr, seq_ty);
          flush_stmt_temps(s.span);

          ValueId arr_slot = fn_->new_value(seq_ty);
          IrInst aalloc;
          aalloc.op = IrOp::Alloca;
          aalloc.result = arr_slot;
          aalloc.type = seq_ty;
          aalloc.span = s.span;
          emit(std::move(aalloc));

          IrInst ast;
          ast.op = IrOp::Store;
          ast.type = seq_ty;
          ast.operands = {arr_slot, arr_v};
          ast.span = s.span;
          emit(std::move(ast));
          scopes_.back().owned_arc_slots.push_back(LocalSlot{arr_slot, seq_ty, false, true, false});

          ValueId idx_slot = fn_->new_value(types_.i64_ty());
          IrInst ialloc;
          ialloc.op = IrOp::Alloca;
          ialloc.result = idx_slot;
          ialloc.type = types_.i64_ty();
          ialloc.span = s.span;
          emit(std::move(ialloc));

          ValueId zero = fn_->new_value(types_.i64_ty());
          IrInst cz;
          cz.op = IrOp::ConstInt;
          cz.result = zero;
          cz.type = types_.i64_ty();
          cz.int_imm = 0;
          cz.span = s.span;
          emit(std::move(cz));

          IrInst ist;
          ist.op = IrOp::Store;
          ist.type = types_.i64_ty();
          ist.operands = {idx_slot, zero};
          ist.span = s.span;
          emit(std::move(ist));

          BlockId hdr_bb = fn_->new_block("forarr_hdr");
          BlockId body_bb = fn_->new_block("forarr_body");
          BlockId step_bb = fn_->new_block("forarr_step");
          BlockId exit_bb = fn_->new_block("forarr_exit");

          IrInst enter;
          enter.op = IrOp::Br;
          enter.type = types_.void_ty();
          enter.target_bb = hdr_bb;
          enter.span = s.span;
          emit(std::move(enter));

          cur_bb_ = hdr_bb;
          ValueId cur_idx = fn_->new_value(types_.i64_ty());
          IrInst ild;
          ild.op = IrOp::Load;
          ild.result = cur_idx;
          ild.type = types_.i64_ty();
          ild.operands = {idx_slot};
          ild.span = s.span;
          emit(std::move(ild));

          ValueId cnt = fn_->new_value(types_.i64_ty());
          IrInst ac;
          ac.op = IrOp::ArrayCount;
          ac.result = cnt;
          ac.type = types_.i64_ty();
          ac.operands = {arr_v};
          ac.span = s.span;
          emit(std::move(ac));

          ValueId ok = fn_->new_value(types_.bool_ty());
          IrInst cmp;
          cmp.op = IrOp::CmpLt;
          cmp.result = ok;
          cmp.type = types_.bool_ty();
          cmp.operands = {cur_idx, cnt};
          cmp.span = s.span;
          emit(std::move(cmp));

          IrInst cbr;
          cbr.op = IrOp::CondBr;
          cbr.type = types_.void_ty();
          cbr.operands = {ok};
          cbr.target_bb = body_bb;
          cbr.else_bb = exit_bb;
          cbr.span = s.span;
          emit(std::move(cbr));

          cur_bb_ = body_bb;
          size_t loop_depth = scopes_.size();
          push_scope();
          if (interner_.str(s.var_name) != "_") {
            ValueId ep = fn_->new_value(elem_ty);
            IrInst gep;
            gep.op = IrOp::ArrayElemPtr;
            gep.result = ep;
            gep.type = elem_ty;
            gep.operands = {arr_v, cur_idx};
            gep.span = s.span;
            emit(std::move(gep));

            ValueId ev = fn_->new_value(elem_ty);
            IrInst eld;
            eld.op = IrOp::Load;
            eld.result = ev;
            eld.type = elem_ty;
            eld.operands = {ep};
            eld.span = s.span;
            emit(std::move(eld));

            bool owned = is_arc(elem_ty);
            if (owned) emit_retain(ev, elem_ty, s.span);

            ValueId vslot = fn_->new_value(elem_ty);
            IrInst va;
            va.op = IrOp::Alloca;
            va.result = vslot;
            va.type = elem_ty;
            va.span = s.span;
            emit(std::move(va));

            IrInst vst;
            vst.op = IrOp::Store;
            vst.type = elem_ty;
            vst.operands = {vslot, ev};
            vst.span = s.span;
            emit(std::move(vst));

            LocalSlot ls{vslot, elem_ty, false, owned, false};
            scopes_.back().locals[s.var_name] = ls;
            if (owned) scopes_.back().owned_arc_slots.push_back(ls);
          }
          loops_.push_back(LoopTargets{step_bb, exit_bb, loop_depth});
          lower_stmt(s.then_body);
          loops_.pop_back();
          pop_scope(s.span);
          if (!cur_terminated()) {
            IrInst br;
            br.op = IrOp::Br;
            br.type = types_.void_ty();
            br.target_bb = step_bb;
            br.span = s.span;
            emit(std::move(br));
          }

          cur_bb_ = step_bb;
          ValueId cur2 = fn_->new_value(types_.i64_ty());
          IrInst ld2;
          ld2.op = IrOp::Load;
          ld2.result = cur2;
          ld2.type = types_.i64_ty();
          ld2.operands = {idx_slot};
          ld2.span = s.span;
          emit(std::move(ld2));

          ValueId one = fn_->new_value(types_.i64_ty());
          IrInst c1;
          c1.op = IrOp::ConstInt;
          c1.result = one;
          c1.type = types_.i64_ty();
          c1.int_imm = 1;
          c1.span = s.span;
          emit(std::move(c1));

          ValueId nxt = fn_->new_value(types_.i64_ty());
          IrInst inc;
          inc.op = IrOp::AddWrap;
          inc.result = nxt;
          inc.type = types_.i64_ty();
          inc.operands = {cur2, one};
          inc.span = s.span;
          emit(std::move(inc));

          IrInst st_nxt;
          st_nxt.op = IrOp::Store;
          st_nxt.type = types_.i64_ty();
          st_nxt.operands = {idx_slot, nxt};
          st_nxt.span = s.span;
          emit(std::move(st_nxt));

          IrInst back;
          back.op = IrOp::Br;
          back.type = types_.void_ty();
          back.target_bb = hdr_bb;
          back.span = s.span;
          emit(std::move(back));

          cur_bb_ = exit_bb;
          pop_scope(s.span);
          break;
        }
        const Expr &rng = mod_.exprs[s.init_expr];
        bool is_closed = (rng.binary_op == BinaryOp::RangeClosed);
        TypeId elem_ty = (*cur_stmt_var_types_)[sid];
        ValueId start_v = lower_expr(rng.lhs);
        ValueId end_v = lower_expr(rng.rhs);
        flush_stmt_temps(s.span);

        ValueId iter_slot = fn_->new_value(elem_ty);
        IrInst alloc;
        alloc.op = IrOp::Alloca;
        alloc.result = iter_slot;
        alloc.type = elem_ty;
        alloc.span = s.span;
        emit(std::move(alloc));

        IrInst st_init;
        st_init.op = IrOp::Store;
        st_init.type = elem_ty;
        st_init.operands = {iter_slot, start_v};
        st_init.span = s.span;
        emit(std::move(st_init));

        BlockId hdr_bb = is_closed ? kInvalidBlock : fn_->new_block("for_hdr");
        BlockId body_bb = fn_->new_block("for_body");
        BlockId step_bb = fn_->new_block("for_step");
        BlockId exit_bb = fn_->new_block("for_exit");

        if (is_closed) {
          BlockId inc_bb = fn_->new_block("for_inc");
          ValueId ok = fn_->new_value(types_.bool_ty());
          IrInst cmp;
          cmp.op = IrOp::CmpLe;
          cmp.result = ok;
          cmp.type = types_.bool_ty();
          cmp.operands = {start_v, end_v};
          cmp.span = s.span;
          emit(std::move(cmp));

          IrInst cbr;
          cbr.op = IrOp::CondBr;
          cbr.type = types_.void_ty();
          cbr.operands = {ok};
          cbr.target_bb = body_bb;
          cbr.else_bb = exit_bb;
          cbr.span = s.span;
          emit(std::move(cbr));

          cur_bb_ = body_bb;
          size_t loop_depth = scopes_.size();
          push_scope();
          if (interner_.str(s.var_name) != "_") {
            ValueId cur_v = fn_->new_value(elem_ty);
            IrInst ld;
            ld.op = IrOp::Load;
            ld.result = cur_v;
            ld.type = elem_ty;
            ld.operands = {iter_slot};
            ld.span = s.span;
            emit(std::move(ld));

            ValueId vslot = fn_->new_value(elem_ty);
            IrInst va;
            va.op = IrOp::Alloca;
            va.result = vslot;
            va.type = elem_ty;
            va.span = s.span;
            emit(std::move(va));

            IrInst vst;
            vst.op = IrOp::Store;
            vst.type = elem_ty;
            vst.operands = {vslot, cur_v};
            vst.span = s.span;
            emit(std::move(vst));
            scopes_.back().locals[s.var_name] = LocalSlot{vslot, elem_ty, false, false};
          }
          loops_.push_back(LoopTargets{step_bb, exit_bb, loop_depth});
          lower_stmt(s.then_body);
          loops_.pop_back();
          pop_scope(s.span);
          if (!cur_terminated()) {
            IrInst br;
            br.op = IrOp::Br;
            br.type = types_.void_ty();
            br.target_bb = step_bb;
            br.span = s.span;
            emit(std::move(br));
          }

          cur_bb_ = step_bb;
          ValueId cur2 = fn_->new_value(elem_ty);
          IrInst ld2;
          ld2.op = IrOp::Load;
          ld2.result = cur2;
          ld2.type = elem_ty;
          ld2.operands = {iter_slot};
          ld2.span = s.span;
          emit(std::move(ld2));

          ValueId at_end = fn_->new_value(types_.bool_ty());
          IrInst eq;
          eq.op = IrOp::CmpEq;
          eq.result = at_end;
          eq.type = types_.bool_ty();
          eq.operands = {cur2, end_v};
          eq.span = s.span;
          emit(std::move(eq));

          IrInst cbr2;
          cbr2.op = IrOp::CondBr;
          cbr2.type = types_.void_ty();
          cbr2.operands = {at_end};
          cbr2.target_bb = exit_bb;
          cbr2.else_bb = inc_bb;
          cbr2.span = s.span;
          emit(std::move(cbr2));

          cur_bb_ = inc_bb;
          ValueId one = fn_->new_value(elem_ty);
          IrInst c1;
          c1.op = IrOp::ConstInt;
          c1.result = one;
          c1.type = elem_ty;
          c1.int_imm = 1;
          c1.span = s.span;
          emit(std::move(c1));

          ValueId nxt = fn_->new_value(elem_ty);
          IrInst inc;
          inc.op = IrOp::AddWrap;
          inc.result = nxt;
          inc.type = elem_ty;
          inc.operands = {cur2, one};
          inc.span = s.span;
          emit(std::move(inc));

          IrInst st_nxt;
          st_nxt.op = IrOp::Store;
          st_nxt.type = elem_ty;
          st_nxt.operands = {iter_slot, nxt};
          st_nxt.span = s.span;
          emit(std::move(st_nxt));

          IrInst back;
          back.op = IrOp::Br;
          back.type = types_.void_ty();
          back.target_bb = body_bb;
          back.span = s.span;
          emit(std::move(back));
        } else {
          IrInst enter;
          enter.op = IrOp::Br;
          enter.type = types_.void_ty();
          enter.target_bb = hdr_bb;
          enter.span = s.span;
          emit(std::move(enter));

          cur_bb_ = hdr_bb;
          ValueId cur_v = fn_->new_value(elem_ty);
          IrInst ld;
          ld.op = IrOp::Load;
          ld.result = cur_v;
          ld.type = elem_ty;
          ld.operands = {iter_slot};
          ld.span = s.span;
          emit(std::move(ld));

          ValueId ok = fn_->new_value(types_.bool_ty());
          IrInst cmp;
          cmp.op = IrOp::CmpLt;
          cmp.result = ok;
          cmp.type = types_.bool_ty();
          cmp.operands = {cur_v, end_v};
          cmp.span = s.span;
          emit(std::move(cmp));

          IrInst cbr;
          cbr.op = IrOp::CondBr;
          cbr.type = types_.void_ty();
          cbr.operands = {ok};
          cbr.target_bb = body_bb;
          cbr.else_bb = exit_bb;
          cbr.span = s.span;
          emit(std::move(cbr));

          cur_bb_ = body_bb;
          size_t loop_depth = scopes_.size();
          push_scope();
          if (interner_.str(s.var_name) != "_") {
            ValueId vslot = fn_->new_value(elem_ty);
            IrInst va;
            va.op = IrOp::Alloca;
            va.result = vslot;
            va.type = elem_ty;
            va.span = s.span;
            emit(std::move(va));

            IrInst vst;
            vst.op = IrOp::Store;
            vst.type = elem_ty;
            vst.operands = {vslot, cur_v};
            vst.span = s.span;
            emit(std::move(vst));
            scopes_.back().locals[s.var_name] = LocalSlot{vslot, elem_ty, false, false};
          }
          loops_.push_back(LoopTargets{step_bb, exit_bb, loop_depth});
          lower_stmt(s.then_body);
          loops_.pop_back();
          pop_scope(s.span);
          if (!cur_terminated()) {
            IrInst br;
            br.op = IrOp::Br;
            br.type = types_.void_ty();
            br.target_bb = step_bb;
            br.span = s.span;
            emit(std::move(br));
          }

          cur_bb_ = step_bb;
          ValueId cur2 = fn_->new_value(elem_ty);
          IrInst ld2;
          ld2.op = IrOp::Load;
          ld2.result = cur2;
          ld2.type = elem_ty;
          ld2.operands = {iter_slot};
          ld2.span = s.span;
          emit(std::move(ld2));

          ValueId one = fn_->new_value(elem_ty);
          IrInst c1;
          c1.op = IrOp::ConstInt;
          c1.result = one;
          c1.type = elem_ty;
          c1.int_imm = 1;
          c1.span = s.span;
          emit(std::move(c1));

          ValueId nxt = fn_->new_value(elem_ty);
          IrInst inc;
          inc.op = IrOp::AddWrap;
          inc.result = nxt;
          inc.type = elem_ty;
          inc.operands = {cur2, one};
          inc.span = s.span;
          emit(std::move(inc));

          IrInst st_nxt;
          st_nxt.op = IrOp::Store;
          st_nxt.type = elem_ty;
          st_nxt.operands = {iter_slot, nxt};
          st_nxt.span = s.span;
          emit(std::move(st_nxt));

          IrInst back;
          back.op = IrOp::Br;
          back.type = types_.void_ty();
          back.target_bb = hdr_bb;
          back.span = s.span;
          emit(std::move(back));
        }

        cur_bb_ = exit_bb;
        break;
      }
      case StmtKind::Switch: {
        ValueId subj = lower_expr(s.cond);
        flush_stmt_temps(s.span);
        TypeId subj_ty = (*cur_expr_types_)[s.cond];
        const TypeInfo &sti = types_.info(subj_ty);
        bool is_enum = (sti.kind == TypeKind::Enum);

        ValueId disc = subj;
        TypeId disc_ty = subj_ty;
        if (is_enum) {
          disc = fn_->new_value(types_.i32_ty());
          IrInst et;
          et.op = IrOp::EnumTag;
          et.result = disc;
          et.type = types_.i32_ty();
          et.operands = {subj};
          et.span = s.span;
          emit(std::move(et));
          disc_ty = types_.i32_ty();
        }

        const auto *case_tags = (is_enum && (*cur_switch_case_tags_).count(sid))
                                    ? &(*cur_switch_case_tags_).at(sid)
                                    : nullptr;

        size_t ncases = s.switch_cases.size();
        std::vector<BlockId> case_bbs(ncases, kInvalidBlock);
        int default_idx = -1;
        for (size_t ci = 0; ci < ncases; ++ci) {
          if (s.switch_cases[ci].is_default) {
            default_idx = static_cast<int>(ci);
            case_bbs[ci] = fn_->new_block("sw_default");
          } else {
            case_bbs[ci] = fn_->new_block("sw_case_" + std::to_string(ci));
          }
        }
        BlockId merge_bb = fn_->new_block("sw_merge");
        BlockId fallback_bb = (default_idx >= 0) ? case_bbs[default_idx] : merge_bb;

        // Emit tag/integer dispatch chain from current block.
        std::vector<size_t> non_defaults;
        for (size_t ci = 0; ci < ncases; ++ci) {
          if (!s.switch_cases[ci].is_default) non_defaults.push_back(ci);
        }
        for (size_t idx = 0; idx < non_defaults.size(); ++idx) {
          size_t ci = non_defaults[idx];
          const SwitchCase &sc = s.switch_cases[ci];
          uint64_t pat_val = 0;
          if (is_enum) {
            pat_val = (case_tags && ci < case_tags->size()) ? (*case_tags)[ci] : 0;
          } else {
            pat_val = sc.is_neg_int
                          ? static_cast<uint64_t>(-static_cast<int64_t>(sc.int_value))
                          : sc.int_value;
          }
          ValueId cv = fn_->new_value(disc_ty);
          IrInst cinst;
          cinst.op = IrOp::ConstInt;
          cinst.result = cv;
          cinst.type = disc_ty;
          cinst.int_imm = pat_val;
          cinst.span = sc.span;
          emit(std::move(cinst));

          ValueId eq = fn_->new_value(types_.bool_ty());
          IrInst cmp;
          cmp.op = IrOp::CmpEq;
          cmp.result = eq;
          cmp.type = types_.bool_ty();
          cmp.operands = {disc, cv};
          cmp.span = sc.span;
          emit(std::move(cmp));

          BlockId next_bb = (idx + 1 < non_defaults.size())
                                ? fn_->new_block("sw_test_" + std::to_string(idx + 1))
                                : fallback_bb;
          IrInst cbr;
          cbr.op = IrOp::CondBr;
          cbr.type = types_.void_ty();
          cbr.operands = {eq};
          cbr.target_bb = case_bbs[ci];
          cbr.else_bb = next_bb;
          cbr.span = sc.span;
          emit(std::move(cbr));

          if (idx + 1 < non_defaults.size()) cur_bb_ = next_bb;
        }
        if (non_defaults.empty()) {
          IrInst br;
          br.op = IrOp::Br;
          br.type = types_.void_ty();
          br.target_bb = fallback_bb;
          br.span = s.span;
          emit(std::move(br));
        }

        bool any_reaches_merge = (default_idx < 0 && !is_enum);
        for (size_t ci = 0; ci < ncases; ++ci) {
          const SwitchCase &sc = s.switch_cases[ci];
          cur_bb_ = case_bbs[ci];
          push_scope();
          if (is_enum && !sc.is_default && case_tags && ci < case_tags->size()) {
            uint32_t tag = (*case_tags)[ci];
            const auto &v = sti.variants[tag];
            for (size_t bi = 0;
                 bi < sc.bindings.size() && bi < v.payload_types.size(); ++bi) {
              if (interner_.str(sc.bindings[bi]) == "_") continue;
              TypeId bt = v.payload_types[bi];
              ValueId pv = fn_->new_value(bt);
              IrInst ep;
              ep.op = IrOp::EnumPayload;
              ep.result = pv;
              ep.type = bt;
              ep.aux_index = (tag << 16) | static_cast<uint32_t>(bi);
              ep.operands = {subj};
              ep.span = sc.span;
              emit(std::move(ep));

              ValueId slot = fn_->new_value(bt);
              IrInst alloc;
              alloc.op = IrOp::Alloca;
              alloc.result = slot;
              alloc.type = bt;
              alloc.span = sc.span;
              emit(std::move(alloc));

              bool owned = is_arc(bt);
              if (owned) emit_retain(pv, bt, sc.span);

              IrInst st;
              st.op = IrOp::Store;
              st.type = bt;
              st.operands = {slot, pv};
              st.span = sc.span;
              emit(std::move(st));

              LocalSlot ls{slot, bt, false, owned};
              scopes_.back().locals[sc.bindings[bi]] = ls;
              if (owned) scopes_.back().owned_arc_slots.push_back(ls);
            }
          }
          for (StmtId bs : sc.body) {
            lower_stmt(bs);
            if (cur_terminated()) break;
          }
          pop_scope(sc.span);
          if (!cur_terminated()) {
            any_reaches_merge = true;
            IrInst br;
            br.op = IrOp::Br;
            br.type = types_.void_ty();
            br.target_bb = merge_bb;
            br.span = sc.span;
            emit(std::move(br));
          }
        }

        cur_bb_ = merge_bb;
        if (!any_reaches_merge && default_idx >= 0) {
          IrInst u;
          u.op = IrOp::Unreachable;
          u.type = types_.void_ty();
          u.span = s.span;
          emit(std::move(u));
        } else if (!any_reaches_merge && is_enum) {
          // Exhaustive enum switch where every case returned/branched away.
          IrInst u;
          u.op = IrOp::Unreachable;
          u.type = types_.void_ty();
          u.span = s.span;
          emit(std::move(u));
        }
        break;
      }
      case StmtKind::DoCatch: {
        TypeId err_ty = (*cur_stmt_var_types_)[sid];
        ValueId err_slot = fn_->new_value(err_ty);
        IrInst alloc;
        alloc.op = IrOp::Alloca;
        alloc.result = err_slot;
        alloc.type = err_ty;
        alloc.span = s.span;
        emit(std::move(alloc));

        BlockId catch_bb = fn_->new_block("catch_bb");
        BlockId merge_bb = fn_->new_block("docatch_merge");

        catch_stack_.push_back(CatchTarget{catch_bb, err_slot, err_ty, scopes_.size()});
        lower_stmt(s.then_body);
        catch_stack_.pop_back();

        bool reaches_merge = false;
        if (!cur_terminated()) {
          reaches_merge = true;
          IrInst br;
          br.op = IrOp::Br;
          br.type = types_.void_ty();
          br.target_bb = merge_bb;
          br.span = s.span;
          emit(std::move(br));
        }

        cur_bb_ = catch_bb;
        push_scope();
        if (s.var_name != kInvalidSymbolId && interner_.str(s.var_name) != "_") {
          bool owned = is_arc(err_ty);
          LocalSlot ls{err_slot, err_ty, false, owned};
          scopes_.back().locals[s.var_name] = ls;
          if (owned) scopes_.back().owned_arc_slots.push_back(ls);
        } else if (is_arc(err_ty)) {
          scopes_.back().owned_arc_slots.push_back(LocalSlot{err_slot, err_ty, false, true});
        }
        lower_stmt(s.else_body);
        pop_scope(s.span);
        if (!cur_terminated()) {
          reaches_merge = true;
          IrInst br;
          br.op = IrOp::Br;
          br.type = types_.void_ty();
          br.target_bb = merge_bb;
          br.span = s.span;
          emit(std::move(br));
        }

        cur_bb_ = merge_bb;
        if (!reaches_merge) {
          IrInst u;
          u.op = IrOp::Unreachable;
          u.type = types_.void_ty();
          u.span = s.span;
          emit(std::move(u));
        }
        break;
      }
      case StmtKind::Break: {
        if (!loops_.empty()) {
          emit_scope_releases(loops_.back().scope_depth, s.span);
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
          emit_scope_releases(loops_.back().scope_depth, s.span);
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
        ValueId rv = kInvalidValue;
        if (s.value != kInvalidExpr) {
          if (is_arc(fn_->return_type)) {
            // Direct ownership transfer when returning a local owned ARC variable.
            const Expr &re = mod_.exprs[s.value];
            if (re.kind == ExprKind::Ident) {
              const LocalSlot *slot = lookup_local(re.ident);
              if (slot && slot->is_owned_arc) {
                ValueId loaded = fn_->new_value(slot->type);
                IrInst ld;
                ld.op = IrOp::Load;
                ld.result = loaded;
                ld.type = slot->type;
                ld.operands = {slot->addr};
                ld.span = s.span;
                emit(std::move(ld));

                ValueId z = emit_const_null(slot->type, s.span);
                IrInst st;
                st.op = IrOp::Store;
                st.type = slot->type;
                st.operands = {slot->addr, z};
                st.span = s.span;
                emit(std::move(st));
                rv = coerce_niche(loaded, slot->type, fn_->return_type, s.span);
              }
            }
            if (rv == kInvalidValue) {
              rv = lower_owned_expr(s.value, fn_->return_type);
            }
          } else {
            TypeId re_ty = (*cur_expr_types_)[s.value];
            rv = coerce_niche(lower_expr(s.value), re_ty, fn_->return_type, s.span);
          }
          flush_stmt_temps(s.span);
        }
        emit_scope_releases(0, s.span);
        IrInst ret;
        ret.op = IrOp::Ret;
        ret.type = fn_->return_type;
        ret.span = s.span;
        if (rv != kInvalidValue) ret.operands.push_back(rv);
        emit(std::move(ret));
        break;
      }
      case StmtKind::Assign: {
        TypeId ty = (*cur_expr_types_)[s.target];
        if (s.assign_op == AssignOp::Assign && is_weak_lvalue(s.target)) {
          TypeId rhs_ty = (*cur_expr_types_)[s.value];
          ValueId rhs_v = lower_expr(s.value);
          rhs_v = coerce_niche(rhs_v, rhs_ty, ty, s.span);
          ValueId addr = lower_lvalue_addr(s.target);
          if (addr != kInvalidValue && rhs_v != kInvalidValue) {
            emit_weak_store(addr, rhs_v, ty, s.span);
          }
          flush_stmt_temps(s.span);
          break;
        }
        if (s.assign_op == AssignOp::Assign && is_arc(ty)) {
          // Evaluate RHS (+1) BEFORE loading/releasing old LHS so `cur = cur.next`
          // and `x = x` never free the object prematurely!
          ValueId new_val = lower_owned_expr(s.value, ty);
          ValueId addr = lower_lvalue_addr(s.target);
          flush_stmt_temps(s.span);
          if (addr == kInvalidValue || new_val == kInvalidValue) break;

          ValueId old_val = fn_->new_value(ty);
          IrInst ld;
          ld.op = IrOp::Load;
          ld.result = old_val;
          ld.type = ty;
          ld.operands = {addr};
          ld.span = s.span;
          emit(std::move(ld));

          IrInst st;
          st.op = IrOp::Store;
          st.type = ty;
          st.operands = {addr, new_val};
          st.span = s.span;
          emit(std::move(st));

          emit_release(old_val, ty, s.span);
          break;
        }

        ValueId addr = lower_lvalue_addr(s.target);
        TypeId rhs_ty = (*cur_expr_types_)[s.value];
        ValueId rhs = lower_expr(s.value);
        if (s.assign_op == AssignOp::Assign) {
          rhs = coerce_niche(rhs, rhs_ty, ty, s.span);
        }
        flush_stmt_temps(s.span);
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
        flush_stmt_temps(s.span);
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
        flush_stmt_temps(s.span);
        break;
      case StmtKind::Defer:
        if (!scopes_.empty() && s.then_body != kInvalidStmt) {
          scopes_.back().defers.push_back(s.then_body);
        }
        break;
      case StmtKind::Throw: {
        TypeId ety = (*cur_expr_types_)[s.value];
        ValueId ev = is_arc(ety) ? lower_owned_expr(s.value, ety) : lower_expr(s.value);
        emit_throw_value(ev, ety, s.span);
        stmt_temps_.clear();
        break;
      }
    }
  }

  ValueId lower_call_arg(ExprId ae, TypeId param_ty, OwnershipMod om, SourceSpan sp) {
    if (om == OwnershipMod::Inout) {
      ExprId target = ae;
      if (mod_.exprs[ae].kind == ExprKind::Unary &&
          mod_.exprs[ae].unary_op == UnaryOp::Inout) {
        target = mod_.exprs[ae].lhs;
      }
      return lower_lvalue_addr(target);
    }
    if (is_arc(param_ty)) {
      if (om == OwnershipMod::Move) {
        return lower_owned_expr(ae, param_ty);
      }
      // Borrowed (+0) or Default immutable (+0) ARC parameter:
      // Local variable or self -> zero retain, zero release!
      const Expr &aexpr = mod_.exprs[ae];
      ExprId inner_id = ae;
      if (aexpr.kind == ExprKind::Unary && aexpr.unary_op == UnaryOp::Borrow) {
        inner_id = aexpr.lhs;
      }
      const Expr &inner = mod_.exprs[inner_id];
      if (inner.kind == ExprKind::NilLit) {
        return emit_const_null(param_ty, sp);
      }
      if (inner.kind == ExprKind::Ident || inner.kind == ExprKind::Self ||
          inner.kind == ExprKind::Super) {
        ValueId v = lower_expr(inner_id);
        return coerce_niche(v, (*cur_expr_types_)[inner_id], param_ty, sp);
      }
      // Rvalue or class field expression: keep +1 alive until statement end.
      ValueId owned = lower_owned_expr(inner_id, param_ty);
      stmt_temps_.push_back({owned, param_ty});
      return owned;
    }
    ValueId v = lower_expr(ae);
    return coerce_niche(v, (*cur_expr_types_)[ae], param_ty, sp);
  }

  ValueId lower_call_raw(const Expr &e, ExprId eid) {
    auto cit = (*cur_calls_).find(eid);
    if (cit == (*cur_calls_).end()) return kInvalidValue;
    const ResolvedCall &rc = cit->second;
    TypeId ty = (*cur_expr_types_)[eid];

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
    if (rc.kind == CallTargetKind::ArrayAppend) {
      TypeId elem_ty = types_.info(rc.target_type).inner;
      ValueId arr = lower_expr(rc.receiver);
      TypeId arg_ty = (*cur_expr_types_)[rc.ordered_args[0]];
      ValueId val = coerce_niche(lower_expr(rc.ordered_args[0]), arg_ty, elem_ty, e.span);
      IrInst ap;
      ap.op = IrOp::ArrayPush;
      ap.type = elem_ty;
      ap.operands = {arr, val};
      ap.span = e.span;
      emit(std::move(ap));
      return kInvalidValue;
    }
    if (rc.kind == CallTargetKind::ArrayPop) {
      ValueId arr = lower_expr(rc.receiver);
      ValueId r = fn_->new_value(ty);
      IrInst ap;
      ap.op = IrOp::ArrayPop;
      ap.result = r;
      ap.type = ty;
      ap.operands = {arr};
      ap.span = e.span;
      emit(std::move(ap));
      return r;
    }
    if (rc.kind == CallTargetKind::TaskGroupNew) {
      ValueId r = fn_->new_value(types_.task_group_ty());
      IrInst tg;
      tg.op = IrOp::TaskGroupNew;
      tg.result = r;
      tg.type = types_.task_group_ty();
      tg.span = e.span;
      emit(std::move(tg));
      return r;
    }
    if (rc.kind == CallTargetKind::TaskGroupAdd) {
      ValueId g = lower_expr(rc.receiver);
      ValueId clos = lower_expr(rc.ordered_args[0]);
      IrInst tg;
      tg.op = IrOp::TaskGroupAdd;
      tg.type = types_.void_ty();
      tg.operands = {g, clos};
      tg.span = e.span;
      emit(std::move(tg));
      return kInvalidValue;
    }
    if (rc.kind == CallTargetKind::TaskGroupWait ||
        rc.kind == CallTargetKind::TaskGroupCancel) {
      ValueId g = lower_expr(rc.receiver);
      IrInst tg;
      tg.op = (rc.kind == CallTargetKind::TaskGroupWait) ? IrOp::TaskGroupWait
                                                         : IrOp::TaskGroupCancel;
      tg.type = types_.void_ty();
      tg.operands = {g};
      tg.span = e.span;
      emit(std::move(tg));
      return kInvalidValue;
    }
    if (rc.kind == CallTargetKind::TaskRun) {
      ValueId clos = lower_expr(rc.ordered_args[0]);
      ValueId r = fn_->new_value(types_.i64_ty());
      IrInst tr;
      tr.op = IrOp::TaskRun;
      tr.result = r;
      tr.type = types_.i64_ty();
      tr.operands = {clos};
      tr.span = e.span;
      emit(std::move(tr));
      return r;
    }
    if (rc.kind == CallTargetKind::Indirect) {
      ValueId callee_v = lower_expr(rc.receiver);
      const TypeInfo &fti = types_.info(rc.target_type);
      std::vector<ValueId> ops;
      ops.reserve(rc.ordered_args.size() + 1);
      ops.push_back(callee_v);
      for (size_t i = 0; i < rc.ordered_args.size(); ++i) {
        ops.push_back(lower_call_arg(rc.ordered_args[i], fti.param_types[i],
                                     OwnershipMod::Borrow, e.span));
      }
      ValueId r = (fti.return_type == types_.void_ty())
                      ? kInvalidValue
                      : fn_->new_value(fti.return_type);
      IrInst ci;
      ci.op = IrOp::CallIndirect;
      ci.result = r;
      ci.type = fti.return_type;
      ci.operands = std::move(ops);
      ci.span = e.span;
      emit(std::move(ci));
      return r;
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
    if (rc.kind == CallTargetKind::EnumVariant) {
      std::vector<ValueId> vals;
      const auto &v = types_.info(ty).variants[rc.variant_tag];
      for (size_t i = 0; i < rc.ordered_args.size(); ++i) {
        TypeId pty = v.payload_types[i];
        vals.push_back(is_arc(pty) ? lower_owned_expr(rc.ordered_args[i], pty)
                                   : lower_expr(rc.ordered_args[i]));
      }
      ValueId r = fn_->new_value(ty);
      IrInst ei;
      ei.op = IrOp::EnumInit;
      ei.result = r;
      ei.type = ty;
      ei.aux_index = rc.variant_tag;
      ei.operands = std::move(vals);
      ei.span = e.span;
      emit(std::move(ei));
      return r;
    }
    if (rc.kind == CallTargetKind::ClassCtor) {
      ValueId obj = fn_->new_value(ty);
      IrInst ao;
      ao.op = IrOp::AllocObject;
      ao.result = obj;
      ao.type = ty;
      ao.span = e.span;
      emit(std::move(ao));

      if (rc.func_decl != kInvalidDecl) {
        const FuncSig &isig = sema_.func_sigs.at(rc.func_decl);
        std::vector<ValueId> args;
        args.reserve(rc.ordered_args.size() + 1);
        args.push_back(obj);
        for (size_t i = 0; i < rc.ordered_args.size(); ++i) {
          args.push_back(lower_call_arg(rc.ordered_args[i], isig.param_types[i],
                                        isig.param_ownership[i], e.span));
        }
        IrInst call;
        call.op = IrOp::CallDirect;
        call.type = types_.void_ty();
        call.callee_name = isig.link_name;
        call.operands = std::move(args);
        call.span = e.span;
        emit(std::move(call));
      } else {
        const TypeInfo &ti = types_.info(ty);
        for (uint32_t i = 0; i < ti.fields.size() && i < rc.ordered_args.size(); ++i) {
          TypeId fty = ti.fields[i].type;
          ValueId fv = is_arc(fty) ? lower_owned_expr(rc.ordered_args[i], fty)
                                   : lower_expr(rc.ordered_args[i]);
          ValueId fp = fn_->new_value(fty);
          IrInst gep;
          gep.op = IrOp::ClassFieldPtr;
          gep.result = fp;
          gep.type = fty;
          gep.aux_index = i;
          gep.operands = {obj};
          gep.span = e.span;
          emit(std::move(gep));

          IrInst st;
          st.op = IrOp::Store;
          st.type = fty;
          st.operands = {fp, fv};
          st.span = e.span;
          emit(std::move(st));
        }
      }
      return obj;
    }
    if (rc.kind == CallTargetKind::Function || rc.kind == CallTargetKind::Method ||
        rc.kind == CallTargetKind::VirtualMethod) {
      const FuncSig &sig =
          (rc.spec_index >= 0)
              ? sema_.specializations[static_cast<size_t>(rc.spec_index)].sig
              : sema_.func_sigs.at(rc.func_decl);
      std::vector<ValueId> args;
      if (rc.kind == CallTargetKind::Method || rc.kind == CallTargetKind::VirtualMethod) {
        args.push_back(lower_call_arg(rc.receiver, sig.owner_type,
                                      OwnershipMod::Borrow, e.span));
      }
      for (size_t i = 0; i < rc.ordered_args.size(); ++i) {
        args.push_back(lower_call_arg(rc.ordered_args[i], sig.param_types[i],
                                      sig.param_ownership[i], e.span));
      }
      if (rc.kind == CallTargetKind::VirtualMethod) {
        ValueId r = (sig.return_type == types_.void_ty())
                        ? kInvalidValue
                        : fn_->new_value(sig.return_type);
        IrInst vc;
        vc.op = IrOp::CallVirtual;
        vc.result = r;
        vc.type = sig.return_type;
        vc.aux_index = rc.vtable_slot;
        vc.callee_name = sig.link_name;
        vc.operands = std::move(args);
        vc.span = e.span;
        emit(std::move(vc));
        return r;
      }
      if (rc.can_throw) {
        TypeId err_ty = rc.error_type;
        ValueId err_slot = fn_->new_value(err_ty);
        IrInst ea;
        ea.op = IrOp::Alloca;
        ea.result = err_slot;
        ea.type = err_ty;
        ea.span = e.span;
        emit(std::move(ea));

        bool has_ret = (sig.return_type != types_.void_ty());
        ValueId ret_slot = kInvalidValue;
        if (has_ret) {
          ret_slot = fn_->new_value(sig.return_type);
          IrInst ra;
          ra.op = IrOp::Alloca;
          ra.result = ret_slot;
          ra.type = sig.return_type;
          ra.span = e.span;
          emit(std::move(ra));
        }

        std::vector<ValueId> ops;
        ops.push_back(err_slot);
        if (has_ret) ops.push_back(ret_slot);
        for (ValueId a : args) ops.push_back(a);

        ValueId threw = fn_->new_value(types_.bool_ty());
        IrInst call;
        call.op = IrOp::CallThrowing;
        call.result = threw;
        call.type = types_.bool_ty();
        call.aux_index = has_ret ? 1u : 0u;
        call.callee_name = sig.link_name;
        call.operands = std::move(ops);
        call.span = e.span;
        emit(std::move(call));

        BlockId err_bb = fn_->new_block("try_err");
        BlockId ok_bb = fn_->new_block("try_ok");
        IrInst cbr;
        cbr.op = IrOp::CondBr;
        cbr.type = types_.void_ty();
        cbr.operands = {threw};
        cbr.target_bb = err_bb;
        cbr.else_bb = ok_bb;
        cbr.span = e.span;
        emit(std::move(cbr));

        cur_bb_ = err_bb;
        ValueId ev = fn_->new_value(err_ty);
        IrInst eld;
        eld.op = IrOp::Load;
        eld.result = ev;
        eld.type = err_ty;
        eld.operands = {err_slot};
        eld.span = e.span;
        emit(std::move(eld));
        emit_throw_value(ev, err_ty, e.span);

        cur_bb_ = ok_bb;
        if (!has_ret) return kInvalidValue;
        ValueId rv = fn_->new_value(sig.return_type);
        IrInst rld;
        rld.op = IrOp::Load;
        rld.result = rv;
        rld.type = sig.return_type;
        rld.operands = {ret_slot};
        rld.span = e.span;
        emit(std::move(rld));
        return rv;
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

  ValueId lower_expr(ExprId eid) {
    if (eid == kInvalidExpr) return kInvalidValue;
    const Expr &e = mod_.exprs[eid];
    TypeId ty = (*cur_expr_types_)[eid];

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
      case ExprKind::NilLit:
        return emit_const_null(ty, e.span);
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
        if (!slot) {
          return lower_fn_ref_expr(e, eid, ty);
        }
        if (slot->is_weak) {
          ValueId r = emit_weak_load(slot->addr, ty, e.span);
          stmt_temps_.push_back({r, ty});
          return r;
        }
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
      case ExprKind::Self:
      case ExprKind::Super: {
        if (self_slot_.addr == kInvalidValue) return kInvalidValue;
        ValueId r = fn_->new_value(self_slot_.type);
        IrInst ld;
        ld.op = IrOp::Load;
        ld.result = r;
        ld.type = self_slot_.type;
        ld.operands = {self_slot_.addr};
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
        if (e.unary_op == UnaryOp::Borrow || e.unary_op == UnaryOp::Inout ||
            e.unary_op == UnaryOp::Try || e.unary_op == UnaryOp::Await) {
          return lower_expr(e.lhs);
        }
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
        if (e.binary_op == BinaryOp::Coalesce) {
          TypeId opt_ty = (*cur_expr_types_)[e.lhs];
          bool arc_res = is_arc(ty);
          ValueId slot = fn_->new_value(ty);
          IrInst alloc;
          alloc.op = IrOp::Alloca;
          alloc.result = slot;
          alloc.type = ty;
          alloc.span = e.span;
          emit(std::move(alloc));

          ValueId opt_v = arc_res ? lower_owned_expr(e.lhs, opt_ty) : lower_expr(e.lhs);
          ValueId ok = fn_->new_value(types_.bool_ty());
          IrInst chk;
          chk.op = IrOp::IsNotNull;
          chk.result = ok;
          chk.type = types_.bool_ty();
          chk.operands = {opt_v};
          chk.span = e.span;
          emit(std::move(chk));

          BlockId some_bb = fn_->new_block("coal_some");
          BlockId nil_bb = fn_->new_block("coal_nil");
          BlockId done_bb = fn_->new_block("coal_done");

          IrInst cbr;
          cbr.op = IrOp::CondBr;
          cbr.type = types_.void_ty();
          cbr.operands = {ok};
          cbr.target_bb = some_bb;
          cbr.else_bb = nil_bb;
          cbr.span = e.span;
          emit(std::move(cbr));

          cur_bb_ = some_bb;
          ValueId uw = fn_->new_value(ty);
          IrInst uwi;
          uwi.op = IrOp::UnwrapNiche;
          uwi.result = uw;
          uwi.type = ty;
          uwi.operands = {opt_v};
          uwi.span = e.span;
          emit(std::move(uwi));
          IrInst st1;
          st1.op = IrOp::Store;
          st1.type = ty;
          st1.operands = {slot, uw};
          st1.span = e.span;
          emit(std::move(st1));
          IrInst br1;
          br1.op = IrOp::Br;
          br1.type = types_.void_ty();
          br1.target_bb = done_bb;
          br1.span = e.span;
          emit(std::move(br1));

          cur_bb_ = nil_bb;
          TypeId rhs_ty = (*cur_expr_types_)[e.rhs];
          ValueId rv = arc_res ? lower_owned_expr(e.rhs, ty)
                               : coerce_niche(lower_expr(e.rhs), rhs_ty, ty, e.span);
          IrInst st2;
          st2.op = IrOp::Store;
          st2.type = ty;
          st2.operands = {slot, rv};
          st2.span = e.span;
          emit(std::move(st2));
          IrInst br2;
          br2.op = IrOp::Br;
          br2.type = types_.void_ty();
          br2.target_bb = done_bb;
          br2.span = e.span;
          emit(std::move(br2));

          cur_bb_ = done_bb;
          ValueId res = fn_->new_value(ty);
          IrInst ld;
          ld.op = IrOp::Load;
          ld.result = res;
          ld.type = ty;
          ld.operands = {slot};
          ld.span = e.span;
          emit(std::move(ld));
          if (arc_res) stmt_temps_.push_back({res, ty});
          return res;
        }
        if (e.binary_op == BinaryOp::LogAnd || e.binary_op == BinaryOp::LogOr) {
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
        TypeId lty = (*cur_expr_types_)[e.lhs];
        TypeId rty = (*cur_expr_types_)[e.rhs];
        rv = coerce_niche(rv, rty, lty, e.span);
        lv = coerce_niche(lv, lty, rty, e.span);

        if (lty == types_.string_ty() && e.binary_op == BinaryOp::Add) {
          ValueId r = fn_->new_value(types_.string_ty());
          IrInst sc;
          sc.op = IrOp::StrConcat;
          sc.result = r;
          sc.type = types_.string_ty();
          sc.operands = {lv, rv};
          sc.span = e.span;
          emit(std::move(sc));
          return r;
        }
        if (lty == types_.string_ty() &&
            (e.binary_op == BinaryOp::Eq || e.binary_op == BinaryOp::Ne)) {
          ValueId eq = fn_->new_value(types_.bool_ty());
          IrInst se;
          se.op = IrOp::StrEq;
          se.result = eq;
          se.type = types_.bool_ty();
          se.operands = {lv, rv};
          se.span = e.span;
          emit(std::move(se));
          if (e.binary_op == BinaryOp::Ne) {
            ValueId ne = fn_->new_value(types_.bool_ty());
            IrInst nt;
            nt.op = IrOp::LogNot;
            nt.result = ne;
            nt.type = types_.bool_ty();
            nt.operands = {eq};
            nt.span = e.span;
            emit(std::move(nt));
            return ne;
          }
          return eq;
        }

        bool is_flt = types_.is_float(lty);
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
        auto eit = (*cur_enum_variant_tag_).find(eid);
        if (eit != (*cur_enum_variant_tag_).end()) {
          ValueId r = fn_->new_value(ty);
          IrInst ci;
          if (types_.info(ty).enum_payload_size > 0) {
            ci.op = IrOp::EnumInit;
            ci.aux_index = eit->second;
          } else {
            ci.op = IrOp::ConstInt;
            ci.int_imm = eit->second;
          }
          ci.result = r;
          ci.type = ty;
          ci.span = e.span;
          emit(std::move(ci));
          return r;
        }
        TypeId base_ty_pre = (*cur_expr_types_)[e.lhs];
        if (types_.info(base_ty_pre).kind == TypeKind::Array) {
          ValueId base = lower_expr(e.lhs);
          std::string_view mname = interner_.str(e.ident);
          ValueId cnt = fn_->new_value(types_.i64_ty());
          IrInst ac;
          ac.op = IrOp::ArrayCount;
          ac.result = cnt;
          ac.type = types_.i64_ty();
          ac.operands = {base};
          ac.span = e.span;
          emit(std::move(ac));
          if (mname == "isEmpty") {
            ValueId z = fn_->new_value(types_.i64_ty());
            IrInst cz;
            cz.op = IrOp::ConstInt;
            cz.result = z;
            cz.type = types_.i64_ty();
            cz.int_imm = 0;
            cz.span = e.span;
            emit(std::move(cz));
            ValueId eq = fn_->new_value(types_.bool_ty());
            IrInst cmp;
            cmp.op = IrOp::CmpEq;
            cmp.result = eq;
            cmp.type = types_.bool_ty();
            cmp.operands = {cnt, z};
            cmp.span = e.span;
            emit(std::move(cmp));
            return eq;
          }
          return cnt;
        }
        if (types_.info(base_ty_pre).kind == TypeKind::String) {
          ValueId base = lower_expr(e.lhs);
          std::string_view mname = interner_.str(e.ident);
          ValueId len = fn_->new_value(types_.i64_ty());
          IrInst sl;
          sl.op = IrOp::StringLen;
          sl.result = len;
          sl.type = types_.i64_ty();
          sl.operands = {base};
          sl.span = e.span;
          emit(std::move(sl));
          if (mname == "isEmpty") {
            ValueId z = fn_->new_value(types_.i64_ty());
            IrInst cz;
            cz.op = IrOp::ConstInt;
            cz.result = z;
            cz.type = types_.i64_ty();
            cz.int_imm = 0;
            cz.span = e.span;
            emit(std::move(cz));
            ValueId eq = fn_->new_value(types_.bool_ty());
            IrInst cmp;
            cmp.op = IrOp::CmpEq;
            cmp.result = eq;
            cmp.type = types_.bool_ty();
            cmp.operands = {len, z};
            cmp.span = e.span;
            emit(std::move(cmp));
            return eq;
          }
          return len;
        }
        if (types_.info(base_ty_pre).kind == TypeKind::TaskGroup) {
          ValueId base = lower_expr(e.lhs);
          ValueId res = fn_->new_value(types_.bool_ty());
          IrInst ic;
          ic.op = IrOp::TaskGroupIsCancelled;
          ic.result = res;
          ic.type = types_.bool_ty();
          ic.operands = {base};
          ic.span = e.span;
          emit(std::move(ic));
          return res;
        }
        auto fit = (*cur_member_field_idx_).find(eid);
        if (fit == (*cur_member_field_idx_).end()) return kInvalidValue;
        TypeId base_ty = (*cur_expr_types_)[e.lhs];
        ValueId base = lower_expr(e.lhs);
        if (types_.info(base_ty).kind == TypeKind::Class) {
          ValueId fp = fn_->new_value(ty);
          IrInst gep;
          gep.op = IrOp::ClassFieldPtr;
          gep.result = fp;
          gep.type = ty;
          gep.aux_index = fit->second;
          gep.operands = {base};
          gep.span = e.span;
          emit(std::move(gep));

          if (types_.info(base_ty).fields[fit->second].is_weak) {
            ValueId r = emit_weak_load(fp, ty, e.span);
            stmt_temps_.push_back({r, ty});
            return r;
          }
          ValueId r = fn_->new_value(ty);
          IrInst ld;
          ld.op = IrOp::Load;
          ld.result = r;
          ld.type = ty;
          ld.operands = {fp};
          ld.span = e.span;
          emit(std::move(ld));
          return r;
        }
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
      case ExprKind::Ternary: {
        bool arc_res = is_arc(ty);
        ValueId slot = fn_->new_value(ty);
        IrInst alloc;
        alloc.op = IrOp::Alloca;
        alloc.result = slot;
        alloc.type = ty;
        alloc.span = e.span;
        emit(std::move(alloc));

        ValueId cv = lower_expr(e.lhs);
        BlockId t_bb = fn_->new_block("tern_then");
        BlockId f_bb = fn_->new_block("tern_else");
        BlockId m_bb = fn_->new_block("tern_merge");
        IrInst cbr;
        cbr.op = IrOp::CondBr;
        cbr.type = types_.void_ty();
        cbr.operands = {cv};
        cbr.target_bb = t_bb;
        cbr.else_bb = f_bb;
        cbr.span = e.span;
        emit(std::move(cbr));

        cur_bb_ = t_bb;
        TypeId tty = (*cur_expr_types_)[e.rhs];
        ValueId tv = arc_res ? lower_owned_expr(e.rhs, ty)
                             : coerce_niche(lower_expr(e.rhs), tty, ty, e.span);
        IrInst st1;
        st1.op = IrOp::Store;
        st1.type = ty;
        st1.operands = {slot, tv};
        st1.span = e.span;
        emit(std::move(st1));
        IrInst br1;
        br1.op = IrOp::Br;
        br1.type = types_.void_ty();
        br1.target_bb = m_bb;
        br1.span = e.span;
        emit(std::move(br1));

        cur_bb_ = f_bb;
        TypeId fty = (*cur_expr_types_)[e.else_expr];
        ValueId fv = arc_res ? lower_owned_expr(e.else_expr, ty)
                             : coerce_niche(lower_expr(e.else_expr), fty, ty, e.span);
        IrInst st2;
        st2.op = IrOp::Store;
        st2.type = ty;
        st2.operands = {slot, fv};
        st2.span = e.span;
        emit(std::move(st2));
        IrInst br2;
        br2.op = IrOp::Br;
        br2.type = types_.void_ty();
        br2.target_bb = m_bb;
        br2.span = e.span;
        emit(std::move(br2));

        cur_bb_ = m_bb;
        ValueId res = fn_->new_value(ty);
        IrInst ld;
        ld.op = IrOp::Load;
        ld.result = res;
        ld.type = ty;
        ld.operands = {slot};
        ld.span = e.span;
        emit(std::move(ld));
        if (arc_res) stmt_temps_.push_back({res, ty});
        return res;
      }
      case ExprKind::OptionalMember: {
        auto fit = (*cur_member_field_idx_).find(eid);
        if (fit == (*cur_member_field_idx_).end()) return emit_const_null(ty, e.span);
        TypeId opt_base_ty = (*cur_expr_types_)[e.lhs];
        TypeId base_ty = types_.info(opt_base_ty).inner;
        const FieldLayout &fl = types_.info(base_ty).fields[fit->second];
        bool arc_res = is_arc(ty);

        ValueId slot = fn_->new_value(ty);
        IrInst alloc;
        alloc.op = IrOp::Alloca;
        alloc.result = slot;
        alloc.type = ty;
        alloc.span = e.span;
        emit(std::move(alloc));

        ValueId opt_v = lower_expr(e.lhs);
        ValueId ok = fn_->new_value(types_.bool_ty());
        IrInst chk;
        chk.op = IrOp::IsNotNull;
        chk.result = ok;
        chk.type = types_.bool_ty();
        chk.operands = {opt_v};
        chk.span = e.span;
        emit(std::move(chk));

        BlockId some_bb = fn_->new_block("optmem_some");
        BlockId nil_bb = fn_->new_block("optmem_nil");
        BlockId done_bb = fn_->new_block("optmem_done");
        IrInst cbr;
        cbr.op = IrOp::CondBr;
        cbr.type = types_.void_ty();
        cbr.operands = {ok};
        cbr.target_bb = some_bb;
        cbr.else_bb = nil_bb;
        cbr.span = e.span;
        emit(std::move(cbr));

        cur_bb_ = some_bb;
        ValueId base = fn_->new_value(base_ty);
        IrInst uw;
        uw.op = IrOp::UnwrapNiche;
        uw.result = base;
        uw.type = base_ty;
        uw.operands = {opt_v};
        uw.span = e.span;
        emit(std::move(uw));

        ValueId fv = kInvalidValue;
        if (types_.info(base_ty).kind == TypeKind::Class) {
          ValueId fp = fn_->new_value(fl.type);
          IrInst gep;
          gep.op = IrOp::ClassFieldPtr;
          gep.result = fp;
          gep.type = fl.type;
          gep.aux_index = fit->second;
          gep.operands = {base};
          gep.span = e.span;
          emit(std::move(gep));
          if (fl.is_weak) {
            fv = emit_weak_load(fp, fl.type, e.span);
          } else {
            fv = fn_->new_value(fl.type);
            IrInst fld;
            fld.op = IrOp::Load;
            fld.result = fv;
            fld.type = fl.type;
            fld.operands = {fp};
            fld.span = e.span;
            emit(std::move(fld));
            if (arc_res) emit_retain(fv, fl.type, e.span);
          }
        } else {
          fv = fn_->new_value(fl.type);
          IrInst ex;
          ex.op = IrOp::StructExtract;
          ex.result = fv;
          ex.type = fl.type;
          ex.aux_index = fit->second;
          ex.operands = {base};
          ex.span = e.span;
          emit(std::move(ex));
          if (arc_res) emit_retain(fv, fl.type, e.span);
        }
        ValueId wrapped = coerce_niche(fv, fl.type, ty, e.span);
        IrInst st1;
        st1.op = IrOp::Store;
        st1.type = ty;
        st1.operands = {slot, wrapped};
        st1.span = e.span;
        emit(std::move(st1));
        IrInst br1;
        br1.op = IrOp::Br;
        br1.type = types_.void_ty();
        br1.target_bb = done_bb;
        br1.span = e.span;
        emit(std::move(br1));

        cur_bb_ = nil_bb;
        ValueId nul = emit_const_null(ty, e.span);
        IrInst st2;
        st2.op = IrOp::Store;
        st2.type = ty;
        st2.operands = {slot, nul};
        st2.span = e.span;
        emit(std::move(st2));
        IrInst br2;
        br2.op = IrOp::Br;
        br2.type = types_.void_ty();
        br2.target_bb = done_bb;
        br2.span = e.span;
        emit(std::move(br2));

        cur_bb_ = done_bb;
        ValueId res = fn_->new_value(ty);
        IrInst ld;
        ld.op = IrOp::Load;
        ld.result = res;
        ld.type = ty;
        ld.operands = {slot};
        ld.span = e.span;
        emit(std::move(ld));
        if (arc_res) stmt_temps_.push_back({res, ty});
        return res;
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
        ValueId r = lower_call_raw(e, eid);
        if (r != kInvalidValue && is_arc(ty)) {
          // Rvalue ARC result in non-owning context must be released at stmt end.
          stmt_temps_.push_back({r, ty});
        }
        return r;
      }
      case ExprKind::StringInterp: {
        ValueId acc = kInvalidValue;
        for (ExprId part : e.elements) {
          TypeId pt = (*cur_expr_types_)[part];
          ValueId pv = lower_expr(part);
          if (pt != types_.string_ty()) {
            ValueId sv = fn_->new_value(types_.string_ty());
            IrInst sfv;
            sfv.op = IrOp::StrFromVal;
            sfv.result = sv;
            sfv.type = types_.string_ty();
            sfv.operands = {pv};
            sfv.span = mod_.exprs[part].span;
            emit(std::move(sfv));
            pv = sv;
          }
          if (acc == kInvalidValue) {
            acc = pv;
          } else {
            ValueId nxt = fn_->new_value(types_.string_ty());
            IrInst sc;
            sc.op = IrOp::StrConcat;
            sc.result = nxt;
            sc.type = types_.string_ty();
            sc.operands = {acc, pv};
            sc.span = e.span;
            emit(std::move(sc));
            acc = nxt;
          }
        }
        return acc;
      }
      case ExprKind::ArrayLit: {
        TypeId elem_ty = types_.info(ty).inner;
        uint32_t elem_sz = std::max<uint32_t>(1u, types_.info(elem_ty).size);
        ValueId cap = fn_->new_value(types_.i64_ty());
        IrInst ci;
        ci.op = IrOp::ConstInt;
        ci.result = cap;
        ci.type = types_.i64_ty();
        ci.int_imm = static_cast<uint64_t>(e.elements.size());
        ci.span = e.span;
        emit(std::move(ci));

        ValueId arr = fn_->new_value(ty);
        IrInst an;
        an.op = IrOp::ArrayNew;
        an.result = arr;
        an.type = ty;
        an.aux_index = elem_sz;
        an.int_imm = is_arc(elem_ty) ? 1u : 0u;
        an.operands = {cap};
        an.span = e.span;
        emit(std::move(an));

        for (ExprId el : e.elements) {
          TypeId el_ty = (*cur_expr_types_)[el];
          ValueId ev = coerce_niche(lower_expr(el), el_ty, elem_ty, mod_.exprs[el].span);
          IrInst ap;
          ap.op = IrOp::ArrayPush;
          ap.type = elem_ty;
          ap.operands = {arr, ev};
          ap.span = mod_.exprs[el].span;
          emit(std::move(ap));
        }
        stmt_temps_.push_back({arr, ty});
        return arr;
      }
      case ExprKind::TupleLit: {
        std::vector<ValueId> vals;
        vals.reserve(e.elements.size());
        const TypeInfo &tti = types_.info(ty);
        for (size_t i = 0; i < e.elements.size(); ++i) {
          TypeId ety = (*cur_expr_types_)[e.elements[i]];
          TypeId target_et = (i < tti.fields.size()) ? tti.fields[i].type : ety;
          vals.push_back(coerce_niche(lower_expr(e.elements[i]), ety, target_et,
                                      mod_.exprs[e.elements[i]].span));
        }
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
      case ExprKind::Closure:
        return lower_closure_expr(e, eid, ty);
      case ExprKind::Index: {
        ValueId arr = lower_expr(e.lhs);
        ValueId idx = lower_expr(e.rhs);
        ValueId ep = fn_->new_value(ty);
        IrInst gep;
        gep.op = IrOp::ArrayElemPtr;
        gep.result = ep;
        gep.type = ty;
        gep.operands = {arr, idx};
        gep.span = e.span;
        emit(std::move(gep));

        ValueId r = fn_->new_value(ty);
        IrInst ld;
        ld.op = IrOp::Load;
        ld.result = r;
        ld.type = ty;
        ld.operands = {ep};
        ld.span = e.span;
        emit(std::move(ld));
        return r;
      }
      default:
        return kInvalidValue;
    }
  }

  __attribute__((noinline))
  ValueId lower_fn_ref_expr(const Expr &e, ExprId eid, TypeId ty) {
    auto fnit = cur_fn_refs_->find(eid);
    if (fnit == cur_fn_refs_->end() || !sema_.func_sigs.count(fnit->second)) {
      return kInvalidValue;
    }
    const FuncSig &fsig = sema_.func_sigs.at(fnit->second);
    std::string thunk_name = "awl_thunk_" + fsig.link_name;
    if (!emitted_thunks_.count(thunk_name)) {
      emitted_thunks_.insert(thunk_name);
      IrFunction th;
      th.name = thunk_name;
      th.link_name = thunk_name;
      th.return_type = fsig.return_type;
      th.span = e.span;
      th.params.push_back(IrParam{"__env", types_.raw_ptr_ty(), OwnershipMod::Borrow});
      for (size_t i = 0; i < fsig.param_types.size(); ++i) {
        th.params.push_back(IrParam{"p" + std::to_string(i), fsig.param_types[i],
                                    OwnershipMod::Borrow});
      }
      BlockId ebb = th.new_block("entry");
      std::vector<ValueId> cargs;
      for (size_t i = 0; i < fsig.param_types.size(); ++i) {
        ValueId pv = th.new_value(fsig.param_types[i]);
        IrInst pi;
        pi.op = IrOp::Param;
        pi.result = pv;
        pi.type = fsig.param_types[i];
        pi.aux_index = static_cast<uint32_t>(i + 1);
        pi.span = e.span;
        th.blocks[ebb].insts.push_back(std::move(pi));
        cargs.push_back(pv);
      }
      ValueId cres = (fsig.return_type == types_.void_ty())
                         ? kInvalidValue
                         : th.new_value(fsig.return_type);
      IrInst call;
      call.op = has_flag(fsig.flags, DeclFlags::Extern) ? IrOp::CallExtern
                                                        : IrOp::CallDirect;
      call.result = cres;
      call.type = fsig.return_type;
      call.callee_name = fsig.link_name;
      call.operands = std::move(cargs);
      call.span = e.span;
      th.blocks[ebb].insts.push_back(std::move(call));

      IrInst ret;
      ret.op = IrOp::Ret;
      ret.type = fsig.return_type;
      ret.span = e.span;
      if (cres != kInvalidValue) ret.operands.push_back(cres);
      th.blocks[ebb].insts.push_back(std::move(ret));
      extra_functions_.push_back(std::move(th));
    }
    ValueId nul = emit_const_null(types_.raw_ptr_ty(), e.span);
    ValueId r = fn_->new_value(ty);
    IrInst mc;
    mc.op = IrOp::MakeClosure;
    mc.result = r;
    mc.type = ty;
    mc.callee_name = thunk_name;
    mc.operands = {nul};
    mc.span = e.span;
    emit(std::move(mc));
    return r;
  }

  __attribute__((noinline))
  ValueId lower_closure_expr(const Expr &e, ExprId eid, TypeId ty) {
    auto cit = cur_closures_->find(eid);
    if (cit == cur_closures_->end()) return kInvalidValue;
    const ClosureInfo &ci = cit->second;

    ValueId env_val = kInvalidValue;
    if (ci.env_type != kInvalidTypeId) {
      env_val = fn_->new_value(ci.env_type);
      IrInst ao;
      ao.op = IrOp::AllocObject;
      ao.result = env_val;
      ao.type = ci.env_type;
      ao.span = e.span;
      emit(std::move(ao));

      for (uint32_t fi = 0; fi < ci.captures.size(); ++fi) {
        const ClosureCapture &cap = ci.captures[fi];
        ValueId cv = kInvalidValue;
        if (interner_.str(cap.name) == "self" && self_slot_.addr != kInvalidValue) {
          cv = fn_->new_value(cap.type);
          IrInst ld;
          ld.op = IrOp::Load;
          ld.result = cv;
          ld.type = cap.type;
          ld.operands = {self_slot_.addr};
          ld.span = e.span;
          emit(std::move(ld));
          if (is_arc(cap.type)) emit_retain(cv, cap.type, e.span);
        } else if (const LocalSlot *ls = lookup_local(cap.name)) {
          if (ls->is_weak) {
            cv = emit_weak_load(ls->addr, cap.type, e.span);
          } else {
            cv = fn_->new_value(cap.type);
            IrInst ld;
            ld.op = IrOp::Load;
            ld.result = cv;
            ld.type = cap.type;
            ld.operands = {ls->addr};
            ld.span = e.span;
            emit(std::move(ld));
            if (is_arc(cap.type)) emit_retain(cv, cap.type, e.span);
          }
        }
        if (cv != kInvalidValue) {
          ValueId fp = fn_->new_value(cap.type);
          IrInst gep;
          gep.op = IrOp::ClassFieldPtr;
          gep.result = fp;
          gep.type = cap.type;
          gep.aux_index = fi;
          gep.operands = {env_val};
          gep.span = e.span;
          emit(std::move(gep));

          IrInst st;
          st.op = IrOp::Store;
          st.type = cap.type;
          st.operands = {fp, cv};
          st.span = e.span;
          emit(std::move(st));
        }
      }
    } else {
      env_val = emit_const_null(types_.raw_ptr_ty(), e.span);
    }

    {
      IrFunction *saved_fn = fn_;
      BlockId saved_bb = cur_bb_;
      auto saved_scopes = std::move(scopes_);
      auto saved_loops = std::move(loops_);
      auto saved_catches = std::move(catch_stack_);
      auto saved_temps = std::move(stmt_temps_);
      LocalSlot saved_self = self_slot_;

      IrFunction cfn;
      cfn.name = ci.link_name;
      cfn.link_name = ci.link_name;
      cfn.return_type = ci.return_type;
      cfn.span = e.span;
      TypeId env_param_ty = (ci.env_type != kInvalidTypeId)
                                ? ci.env_type
                                : types_.raw_ptr_ty();
      cfn.params.push_back(IrParam{"__env", env_param_ty, OwnershipMod::Borrow});
      for (size_t i = 0; i < ci.param_types.size(); ++i) {
        cfn.params.push_back(IrParam{std::string(interner_.str(ci.param_names[i])),
                                     ci.param_types[i], OwnershipMod::Borrow});
      }

      fn_ = &cfn;
      scopes_.clear();
      loops_.clear();
      catch_stack_.clear();
      stmt_temps_.clear();
      self_slot_ = LocalSlot{};
      cur_bb_ = cfn.new_block("entry");
      push_scope();

      ValueId env_p = cfn.new_value(env_param_ty);
      IrInst ep_inst;
      ep_inst.op = IrOp::Param;
      ep_inst.result = env_p;
      ep_inst.type = env_param_ty;
      ep_inst.aux_index = 0;
      ep_inst.span = e.span;
      emit(std::move(ep_inst));

      if (ci.env_type != kInvalidTypeId) {
        for (uint32_t fi = 0; fi < ci.captures.size(); ++fi) {
          const ClosureCapture &cap = ci.captures[fi];
          ValueId fp = cfn.new_value(cap.type);
          IrInst gep;
          gep.op = IrOp::ClassFieldPtr;
          gep.result = fp;
          gep.type = cap.type;
          gep.aux_index = fi;
          gep.operands = {env_p};
          gep.span = e.span;
          emit(std::move(gep));

          ValueId fv = cfn.new_value(cap.type);
          IrInst ld;
          ld.op = IrOp::Load;
          ld.result = fv;
          ld.type = cap.type;
          ld.operands = {fp};
          ld.span = e.span;
          emit(std::move(ld));

          ValueId slot = cfn.new_value(cap.type);
          IrInst al;
          al.op = IrOp::Alloca;
          al.result = slot;
          al.type = cap.type;
          al.span = e.span;
          emit(std::move(al));

          IrInst st;
          st.op = IrOp::Store;
          st.type = cap.type;
          st.operands = {slot, fv};
          st.span = e.span;
          emit(std::move(st));

          LocalSlot ls{slot, cap.type, false, false, false};
          if (interner_.str(cap.name) == "self") {
            self_slot_ = ls;
          } else {
            scopes_.back().locals[cap.name] = ls;
          }
        }
      }

      for (size_t i = 0; i < ci.param_types.size(); ++i) {
        TypeId pty = ci.param_types[i];
        ValueId pv = cfn.new_value(pty);
        IrInst pi;
        pi.op = IrOp::Param;
        pi.result = pv;
        pi.type = pty;
        pi.aux_index = static_cast<uint32_t>(i + 1);
        pi.span = e.span;
        emit(std::move(pi));

        ValueId slot = cfn.new_value(pty);
        IrInst al;
        al.op = IrOp::Alloca;
        al.result = slot;
        al.type = pty;
        al.span = e.span;
        emit(std::move(al));

        IrInst st;
        st.op = IrOp::Store;
        st.type = pty;
        st.operands = {slot, pv};
        st.span = e.span;
        emit(std::move(st));
        scopes_.back().locals[ci.param_names[i]] = LocalSlot{slot, pty, false, false, false};
      }

      if (ci.implicit_ret_expr != kInvalidExpr) {
        ValueId rv = is_arc(ci.return_type)
                         ? lower_owned_expr(ci.implicit_ret_expr, ci.return_type)
                         : coerce_niche(lower_expr(ci.implicit_ret_expr),
                                        (*cur_expr_types_)[ci.implicit_ret_expr],
                                        ci.return_type, e.span);
        flush_stmt_temps(e.span);
        emit_scope_releases(0, e.span);
        IrInst ret;
        ret.op = IrOp::Ret;
        ret.type = ci.return_type;
        ret.operands = {rv};
        ret.span = e.span;
        emit(std::move(ret));
      } else {
        lower_stmt(e.closure_body);
        if (!cur_terminated()) {
          if (ci.return_type == types_.void_ty()) {
            emit_scope_releases(0, e.span);
            IrInst ret;
            ret.op = IrOp::Ret;
            ret.type = types_.void_ty();
            ret.span = e.span;
            emit(std::move(ret));
          } else {
            IrInst u;
            u.op = IrOp::Unreachable;
            u.type = types_.void_ty();
            u.span = e.span;
            emit(std::move(u));
          }
        }
      }

      scopes_.pop_back();
      extra_functions_.push_back(std::move(cfn));

      fn_ = saved_fn;
      cur_bb_ = saved_bb;
      scopes_ = std::move(saved_scopes);
      loops_ = std::move(saved_loops);
      catch_stack_ = std::move(saved_catches);
      stmt_temps_ = std::move(saved_temps);
      self_slot_ = saved_self;
    }

    ValueId res = fn_->new_value(ty);
    IrInst mc;
    mc.op = IrOp::MakeClosure;
    mc.result = res;
    mc.type = ty;
    mc.callee_name = ci.link_name;
    mc.operands = {env_val};
    mc.span = e.span;
    emit(std::move(mc));
    stmt_temps_.push_back({res, ty});
    return res;
  }

  const ModuleAst &mod_;
  const SemaResult &sema_;
  const StringInterner &interner_;
  const TypeRegistry &types_;
  const std::vector<TypeId> *cur_expr_types_ = nullptr;
  const std::vector<TypeId> *cur_stmt_var_types_ = nullptr;
  const std::unordered_map<ExprId, ResolvedCall> *cur_calls_ = nullptr;
  const std::unordered_map<ExprId, uint32_t> *cur_member_field_idx_ = nullptr;
  const std::unordered_map<ExprId, uint32_t> *cur_enum_variant_tag_ = nullptr;
  const std::unordered_map<StmtId, std::vector<uint32_t>> *cur_switch_case_tags_ = nullptr;
  const std::unordered_map<StmtId, std::vector<TypeId>> *cur_stmt_tuple_types_ = nullptr;
  const std::unordered_map<ExprId, ClosureInfo> *cur_closures_ = nullptr;
  const std::unordered_map<ExprId, DeclId> *cur_fn_refs_ = nullptr;
  std::vector<IrFunction> extra_functions_;
  std::unordered_set<std::string> emitted_thunks_;
  IrFunction *fn_ = nullptr;
  BlockId cur_bb_ = 0;
  LocalSlot self_slot_;
  std::vector<ScopeFrame> scopes_;
  std::vector<LoopTargets> loops_;
  std::vector<CatchTarget> catch_stack_;
  std::vector<std::pair<ValueId, TypeId>> stmt_temps_;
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
        if (inst.op == IrOp::AllocObject &&
            types.info(inst.type).kind != TypeKind::Class) {
          fail(inst.span, "alloc_object requires a Class type");
        }
        if (inst.op == IrOp::ClassFieldPtr) {
          if (inst.operands.size() != 1 ||
              (inst.operands[0] < fn.value_types.size() &&
               types.info(fn.value_types[inst.operands[0]]).kind != TypeKind::Class)) {
            fail(inst.span, "class_field_ptr requires a Class object operand");
          }
        }
        if ((inst.op == IrOp::Retain || inst.op == IrOp::Release) &&
            (inst.operands.size() != 1 ||
             (inst.operands[0] < fn.value_types.size() &&
              !types.is_awl_refcounted(fn.value_types[inst.operands[0]])))) {
          fail(inst.span, "retain/release requires a refcounted Class or Class? operand");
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
                fn.value_types[inst.operands[0]] != fn.return_type &&
                !types.is_subclass_of(fn.value_types[inst.operands[0]], fn.return_type) &&
                !(types.info(fn.return_type).kind == TypeKind::Optional &&
                  types.info(fn.value_types[inst.operands[0]]).kind == TypeKind::Optional &&
                  types.is_subclass_of(types.info(fn.value_types[inst.operands[0]]).inner,
                                       types.info(fn.return_type).inner))))) {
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
        else if (i.op == IrOp::CallDirect || i.op == IrOp::CallExtern ||
                 i.op == IrOp::CallThrowing || i.op == IrOp::CallVirtual ||
                 i.op == IrOp::MakeClosure) {
          os << " @" << i.callee_name;
          if (i.op == IrOp::CallVirtual) os << " slot#" << i.aux_index;
        }
        for (size_t k = 0; k < i.operands.size(); ++k) {
          os << (k == 0 ? " " : ", ") << "%" << i.operands[k];
        }
        if (i.op == IrOp::StructExtract || i.op == IrOp::FieldPtr ||
            i.op == IrOp::ClassFieldPtr) {
          os << " field#" << i.aux_index;
        } else if (i.op == IrOp::EnumInit) {
          os << " tag#" << i.aux_index;
        } else if (i.op == IrOp::EnumPayload) {
          os << " tag#" << (i.aux_index >> 16) << " field#" << (i.aux_index & 0xFFFFu);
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
