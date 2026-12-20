#include "Interpreter.h"

#include <cmath>
#include <limits>
#include <unordered_map>

namespace awl {

namespace {

enum class ValKind : uint8_t {
  Void = 0,
  Int,
  Float,
  Bool,
  ObjPtr,     // 0 = null, >0 = heap object id
  StackAddr,  // points into frame stack or struct field path
  ClassField, // points to (obj_id, field_idx)
  Aggregate,  // struct fields or enum [tag, payload...]
};

struct Val {
  ValKind kind = ValKind::Void;
  uint64_t bits = 0;
  double flt = 0.0;
  uint32_t obj_id = 0;
  uint32_t slot_id = 0;
  std::vector<uint32_t> field_path;
  std::vector<Val> elems;
};

struct HeapObj {
  TypeId class_ty = kInvalidTypeId;
  int64_t strong_rc = 1;
  bool freed = false;
  std::vector<Val> fields;
};

class IrInterpreter {
 public:
  IrInterpreter(const IrModule &ir, const TypeRegistry &types, uint64_t max_steps)
      : ir_(ir), types_(types), max_steps_(max_steps) {
    for (const IrFunction &f : ir_.functions) {
      funcs_[f.link_name] = &f;
    }
  }

  InterpResult run(const std::string &entry, const std::vector<int64_t> &int_args) {
    auto it = funcs_.find(entry);
    if (it == funcs_.end() || it->second->is_extern) {
      res_.trap = TrapKind::MissingFunction;
      res_.trap_message = "missing function '" + entry + "'";
      return res_;
    }
    const IrFunction &fn = *it->second;
    std::vector<Val> args;
    for (size_t i = 0; i < int_args.size() && i < fn.params.size(); ++i) {
      Val v;
      if (fn.params[i].type == types_.bool_ty()) {
        v.kind = ValKind::Bool;
        v.bits = int_args[i] ? 1 : 0;
      } else {
        v.kind = ValKind::Int;
        v.bits = static_cast<uint64_t>(int_args[i]);
      }
      args.push_back(std::move(v));
    }
    Val out_err;
    bool threw = false;
    Val ret = exec_func(fn, args, &out_err, &threw);
    res_.threw_error = threw;
    res_.retain_ops = retain_ops_;
    res_.release_ops = release_ops_;
    res_.live_objects = live_objects_;
    res_.steps_executed = steps_;
    if (res_.ok()) {
      if (ret.kind == ValKind::Int) res_.int_result = static_cast<int64_t>(ret.bits);
      else if (ret.kind == ValKind::Float) res_.float_result = ret.flt;
      else if (ret.kind == ValKind::Bool) res_.bool_result = (ret.bits != 0);
    }
    return res_;
  }

 private:
  void set_trap(TrapKind k, std::string msg) {
    if (res_.trap == TrapKind::None) {
      res_.trap = k;
      res_.trap_message = std::move(msg);
    }
  }

  Val default_val(TypeId tid) {
    const TypeInfo &ti = types_.info(tid);
    Val v;
    if (types_.is_integer(tid)) {
      v.kind = ValKind::Int;
    } else if (types_.is_float(tid)) {
      v.kind = ValKind::Float;
    } else if (tid == types_.bool_ty()) {
      v.kind = ValKind::Bool;
    } else if (ti.kind == TypeKind::Class || types_.is_niche_optional(tid) ||
               ti.kind == TypeKind::RawPtr || ti.kind == TypeKind::ObjCId) {
      v.kind = ValKind::ObjPtr;
      v.obj_id = 0;
    } else if (ti.kind == TypeKind::Struct) {
      v.kind = ValKind::Aggregate;
      for (const auto &f : ti.fields) v.elems.push_back(default_val(f.type));
    } else if (ti.kind == TypeKind::Enum) {
      if (ti.enum_payload_size == 0) {
        v.kind = ValKind::Int;
      } else {
        v.kind = ValKind::Aggregate;
        Val tag;
        tag.kind = ValKind::Int;
        v.elems.push_back(tag);
      }
    }
    return v;
  }

  uint64_t mask_int(uint64_t v, TypeId tid) const {
    uint32_t bits = types_.int_bit_width(tid);
    if (bits == 0 || bits >= 64) return v;
    uint64_t m = (1ull << bits) - 1ull;
    v &= m;
    if (types_.is_signed_int(tid) && (v & (1ull << (bits - 1)))) {
      v |= ~m;
    }
    return v;
  }

  Val *resolve_addr(std::vector<Val> &stack, const Val &addr) {
    if (addr.kind == ValKind::StackAddr) {
      if (addr.slot_id >= stack.size()) return nullptr;
      Val *cur = &stack[addr.slot_id];
      for (uint32_t idx : addr.field_path) {
        if (cur->kind != ValKind::Aggregate || idx >= cur->elems.size()) return nullptr;
        cur = &cur->elems[idx];
      }
      return cur;
    }
    if (addr.kind == ValKind::ClassField) {
      if (addr.obj_id == 0 || addr.obj_id > heap_.size()) {
        set_trap(TrapKind::NullDeref, "null object field dereference");
        return nullptr;
      }
      HeapObj &o = heap_[addr.obj_id - 1];
      if (o.freed) {
        set_trap(TrapKind::UseAfterFree, "field access on freed object");
        return nullptr;
      }
      if (addr.slot_id >= o.fields.size()) return nullptr;
      return &o.fields[addr.slot_id];
    }
    return nullptr;
  }

  void do_retain(uint32_t obj_id) {
    if (obj_id == 0) return;
    if (obj_id > heap_.size() || heap_[obj_id - 1].freed || heap_[obj_id - 1].strong_rc <= 0) {
      set_trap(TrapKind::UseAfterFree, "retain on deallocated object");
      return;
    }
    ++heap_[obj_id - 1].strong_rc;
    ++retain_ops_;
  }

  void do_release(uint32_t obj_id) {
    if (obj_id == 0) return;
    if (obj_id > heap_.size()) {
      set_trap(TrapKind::OverRelease, "release of invalid object");
      return;
    }
    HeapObj &o = heap_[obj_id - 1];
    ++release_ops_;
    if (o.freed || o.strong_rc <= 0) {
      set_trap(TrapKind::OverRelease, "over-release of object");
      return;
    }
    --o.strong_rc;
    if (o.strong_rc == 0) {
      std::string dname = "awl_deinit_" + types_.format_type(o.class_ty);
      auto dit = funcs_.find(dname);
      if (dit != funcs_.end() && !dit->second->is_extern) {
        Val self_v;
        self_v.kind = ValKind::ObjPtr;
        self_v.obj_id = obj_id;
        Val unused_err;
        bool unused_threw = false;
        exec_func(*dit->second, {self_v}, &unused_err, &unused_threw);
      }
      o.freed = true;
      --live_objects_;
    }
  }

  Val exec_checked_arith(IrOp op, TypeId ty, uint64_t ab, uint64_t bb) {
    uint32_t bits = types_.int_bit_width(ty);
    bool sg = types_.is_signed_int(ty);
    Val out;
    out.kind = ValKind::Int;

    if (sg) {
      int64_t a = static_cast<int64_t>(mask_int(ab, ty));
      int64_t b = static_cast<int64_t>(mask_int(bb, ty));
      __int128 r = 0;
      if (op == IrOp::AddChecked) r = static_cast<__int128>(a) + b;
      else if (op == IrOp::SubChecked) r = static_cast<__int128>(a) - b;
      else r = static_cast<__int128>(a) * b;
      __int128 lo = (bits == 64) ? std::numeric_limits<int64_t>::min() : -(__int128(1) << (bits - 1));
      __int128 hi = (bits == 64) ? std::numeric_limits<int64_t>::max() : ((__int128(1) << (bits - 1)) - 1);
      if (r < lo || r > hi) {
        set_trap(TrapKind::Overflow, "signed integer overflow");
        return out;
      }
      out.bits = mask_int(static_cast<uint64_t>(static_cast<int64_t>(r)), ty);
    } else {
      uint64_t a = mask_int(ab, ty);
      uint64_t b = mask_int(bb, ty);
      unsigned __int128 r = 0;
      if (op == IrOp::AddChecked) r = static_cast<unsigned __int128>(a) + b;
      else if (op == IrOp::SubChecked) {
        if (a < b) {
          set_trap(TrapKind::Overflow, "unsigned integer underflow");
          return out;
        }
        r = a - b;
      } else {
        r = static_cast<unsigned __int128>(a) * b;
      }
      unsigned __int128 hi = (bits == 64) ? std::numeric_limits<uint64_t>::max()
                                          : ((static_cast<unsigned __int128>(1) << bits) - 1);
      if (r > hi) {
        set_trap(TrapKind::Overflow, "unsigned integer overflow");
        return out;
      }
      out.bits = mask_int(static_cast<uint64_t>(r), ty);
    }
    return out;
  }

  Val exec_func(const IrFunction &fn, const std::vector<Val> &args,
                Val *out_err, bool *threw) {
    if (call_depth_ > 256) {
      set_trap(TrapKind::StepBudgetExceeded, "call stack depth exceeded");
      return Val{};
    }
    ++call_depth_;
    std::vector<Val> vals(fn.value_types.size());
    std::vector<Val> stack;
    BlockId bb = 0;

    while (res_.ok()) {
      const IrBlock &blk = fn.blocks[bb];
      bool branched = false;
      for (const IrInst &inst : blk.insts) {
        if (++steps_ > max_steps_) {
          set_trap(TrapKind::StepBudgetExceeded, "step budget exceeded");
          break;
        }
        Val r;
        switch (inst.op) {
          case IrOp::ConstInt:
            r.kind = ValKind::Int;
            r.bits = mask_int(inst.int_imm, inst.type);
            break;
          case IrOp::ConstFloat:
            r.kind = ValKind::Float;
            r.flt = inst.float_imm;
            break;
          case IrOp::ConstBool:
            r.kind = ValKind::Bool;
            r.bits = inst.bool_imm ? 1 : 0;
            break;
          case IrOp::ConstNull:
            r.kind = ValKind::ObjPtr;
            r.obj_id = 0;
            break;
          case IrOp::Param:
            if (inst.aux_index < args.size()) r = args[inst.aux_index];
            break;
          case IrOp::Alloca: {
            uint32_t sid = static_cast<uint32_t>(stack.size());
            stack.push_back(default_val(inst.type));
            r.kind = ValKind::StackAddr;
            r.slot_id = sid;
            break;
          }
          case IrOp::Load: {
            Val *p = resolve_addr(stack, vals[inst.operands[0]]);
            if (p) r = *p;
            break;
          }
          case IrOp::Store: {
            Val *p = resolve_addr(stack, vals[inst.operands[0]]);
            if (p) *p = vals[inst.operands[1]];
            break;
          }
          case IrOp::FieldPtr: {
            r = vals[inst.operands[0]];
            r.field_path.push_back(inst.aux_index);
            break;
          }
          case IrOp::AllocObject: {
            const TypeInfo &ti = types_.info(inst.type);
            HeapObj o;
            o.class_ty = inst.type;
            o.strong_rc = 1;
            for (const auto &f : ti.fields) o.fields.push_back(default_val(f.type));
            heap_.push_back(std::move(o));
            ++live_objects_;
            r.kind = ValKind::ObjPtr;
            r.obj_id = static_cast<uint32_t>(heap_.size());
            break;
          }
          case IrOp::ClassFieldPtr: {
            r.kind = ValKind::ClassField;
            r.obj_id = vals[inst.operands[0]].obj_id;
            r.slot_id = inst.aux_index;
            break;
          }
          case IrOp::IsNotNull:
            r.kind = ValKind::Bool;
            r.bits = (vals[inst.operands[0]].obj_id != 0) ? 1 : 0;
            break;
          case IrOp::WrapNiche:
          case IrOp::UnwrapNiche:
          case IrOp::MoveVal:
            r = vals[inst.operands[0]];
            break;
          case IrOp::Retain:
            do_retain(vals[inst.operands[0]].obj_id);
            break;
          case IrOp::Release:
            do_release(vals[inst.operands[0]].obj_id);
            break;
          case IrOp::AddChecked:
          case IrOp::SubChecked:
          case IrOp::MulChecked:
            r = exec_checked_arith(inst.op, inst.type, vals[inst.operands[0]].bits,
                                   vals[inst.operands[1]].bits);
            break;
          case IrOp::DivChecked:
          case IrOp::RemChecked: {
            bool sg = types_.is_signed_int(inst.type);
            uint32_t bits = types_.int_bit_width(inst.type);
            r.kind = ValKind::Int;
            if (sg) {
              int64_t a = static_cast<int64_t>(mask_int(vals[inst.operands[0]].bits, inst.type));
              int64_t b = static_cast<int64_t>(mask_int(vals[inst.operands[1]].bits, inst.type));
              int64_t lo = (bits == 64) ? std::numeric_limits<int64_t>::min()
                                        : -(int64_t(1) << (bits - 1));
              if (b == 0 || (a == lo && b == -1)) {
                set_trap(TrapKind::DivZero, "division by zero or MIN / -1");
              } else {
                int64_t q = (inst.op == IrOp::DivChecked) ? (a / b) : (a % b);
                r.bits = mask_int(static_cast<uint64_t>(q), inst.type);
              }
            } else {
              uint64_t a = mask_int(vals[inst.operands[0]].bits, inst.type);
              uint64_t b = mask_int(vals[inst.operands[1]].bits, inst.type);
              if (b == 0) {
                set_trap(TrapKind::DivZero, "unsigned division by zero");
              } else {
                uint64_t q = (inst.op == IrOp::DivChecked) ? (a / b) : (a % b);
                r.bits = mask_int(q, inst.type);
              }
            }
            break;
          }
          case IrOp::AddWrap:
            r.kind = ValKind::Int;
            r.bits = mask_int(vals[inst.operands[0]].bits + vals[inst.operands[1]].bits, inst.type);
            break;
          case IrOp::SubWrap:
            r.kind = ValKind::Int;
            r.bits = mask_int(vals[inst.operands[0]].bits - vals[inst.operands[1]].bits, inst.type);
            break;
          case IrOp::MulWrap:
            r.kind = ValKind::Int;
            r.bits = mask_int(vals[inst.operands[0]].bits * vals[inst.operands[1]].bits, inst.type);
            break;
          case IrOp::FAdd: r.kind = ValKind::Float; r.flt = vals[inst.operands[0]].flt + vals[inst.operands[1]].flt; break;
          case IrOp::FSub: r.kind = ValKind::Float; r.flt = vals[inst.operands[0]].flt - vals[inst.operands[1]].flt; break;
          case IrOp::FMul: r.kind = ValKind::Float; r.flt = vals[inst.operands[0]].flt * vals[inst.operands[1]].flt; break;
          case IrOp::FDiv: r.kind = ValKind::Float; r.flt = vals[inst.operands[0]].flt / vals[inst.operands[1]].flt; break;
          case IrOp::Neg:
            if (types_.is_float(inst.type)) {
              r.kind = ValKind::Float;
              r.flt = -vals[inst.operands[0]].flt;
            } else {
              r = exec_checked_arith(IrOp::SubChecked, inst.type, 0, vals[inst.operands[0]].bits);
            }
            break;
          case IrOp::LogNot:
            r.kind = ValKind::Bool;
            r.bits = vals[inst.operands[0]].bits ? 0 : 1;
            break;
          case IrOp::BitNot:
            r.kind = ValKind::Int;
            r.bits = mask_int(~vals[inst.operands[0]].bits, inst.type);
            break;
          case IrOp::BitAnd:
            r.kind = ValKind::Int;
            r.bits = mask_int(vals[inst.operands[0]].bits & vals[inst.operands[1]].bits, inst.type);
            break;
          case IrOp::BitOr:
            r.kind = ValKind::Int;
            r.bits = mask_int(vals[inst.operands[0]].bits | vals[inst.operands[1]].bits, inst.type);
            break;
          case IrOp::BitXor:
            r.kind = ValKind::Int;
            r.bits = mask_int(vals[inst.operands[0]].bits ^ vals[inst.operands[1]].bits, inst.type);
            break;
          case IrOp::Shl:
          case IrOp::Shr: {
            uint32_t bits = types_.int_bit_width(inst.type);
            uint64_t sh = mask_int(vals[inst.operands[1]].bits, inst.type);
            r.kind = ValKind::Int;
            if (sh >= bits) {
              set_trap(TrapKind::ShiftOutOfRange, "shift count out of range");
            } else if (inst.op == IrOp::Shl) {
              r.bits = mask_int(vals[inst.operands[0]].bits << sh, inst.type);
            } else if (types_.is_signed_int(inst.type)) {
              r.bits = mask_int(
                  static_cast<uint64_t>(static_cast<int64_t>(mask_int(vals[inst.operands[0]].bits, inst.type)) >> sh),
                  inst.type);
            } else {
              r.bits = mask_int(mask_int(vals[inst.operands[0]].bits, inst.type) >> sh, inst.type);
            }
            break;
          }
          case IrOp::CmpEq:
          case IrOp::CmpNe:
          case IrOp::CmpLt:
          case IrOp::CmpLe:
          case IrOp::CmpGt:
          case IrOp::CmpGe: {
            TypeId op_ty = fn.value_types[inst.operands[0]];
            const Val &a = vals[inst.operands[0]];
            const Val &b = vals[inst.operands[1]];
            bool res_b = false;
            if (types_.is_float(op_ty)) {
              switch (inst.op) {
                case IrOp::CmpEq: res_b = a.flt == b.flt; break;
                case IrOp::CmpNe: res_b = a.flt != b.flt; break;
                case IrOp::CmpLt: res_b = a.flt < b.flt; break;
                case IrOp::CmpLe: res_b = a.flt <= b.flt; break;
                case IrOp::CmpGt: res_b = a.flt > b.flt; break;
                case IrOp::CmpGe: res_b = a.flt >= b.flt; break;
                default: break;
              }
            } else if (a.kind == ValKind::ObjPtr || b.kind == ValKind::ObjPtr) {
              res_b = (inst.op == IrOp::CmpEq) ? (a.obj_id == b.obj_id) : (a.obj_id != b.obj_id);
            } else if (types_.is_signed_int(op_ty)) {
              int64_t sa = static_cast<int64_t>(mask_int(a.bits, op_ty));
              int64_t sb = static_cast<int64_t>(mask_int(b.bits, op_ty));
              switch (inst.op) {
                case IrOp::CmpEq: res_b = sa == sb; break;
                case IrOp::CmpNe: res_b = sa != sb; break;
                case IrOp::CmpLt: res_b = sa < sb; break;
                case IrOp::CmpLe: res_b = sa <= sb; break;
                case IrOp::CmpGt: res_b = sa > sb; break;
                case IrOp::CmpGe: res_b = sa >= sb; break;
                default: break;
              }
            } else {
              uint64_t ua = mask_int(a.bits, op_ty);
              uint64_t ub = mask_int(b.bits, op_ty);
              switch (inst.op) {
                case IrOp::CmpEq: res_b = ua == ub; break;
                case IrOp::CmpNe: res_b = ua != ub; break;
                case IrOp::CmpLt: res_b = ua < ub; break;
                case IrOp::CmpLe: res_b = ua <= ub; break;
                case IrOp::CmpGt: res_b = ua > ub; break;
                case IrOp::CmpGe: res_b = ua >= ub; break;
                default: break;
              }
            }
            r.kind = ValKind::Bool;
            r.bits = res_b ? 1 : 0;
            break;
          }
          case IrOp::Cast: {
            TypeId src_ty = fn.value_types[inst.operands[0]];
            const Val &v = vals[inst.operands[0]];
            if (types_.is_integer(inst.type)) {
              r.kind = ValKind::Int;
              if (types_.is_float(src_ty)) {
                r.bits = types_.is_signed_int(inst.type)
                             ? static_cast<uint64_t>(static_cast<int64_t>(v.flt))
                             : static_cast<uint64_t>(v.flt);
              } else {
                r.bits = mask_int(v.bits, inst.type);
              }
            } else if (types_.is_float(inst.type)) {
              r.kind = ValKind::Float;
              if (types_.is_signed_int(src_ty)) {
                r.flt = static_cast<double>(static_cast<int64_t>(mask_int(v.bits, src_ty)));
              } else if (types_.is_unsigned_int(src_ty)) {
                r.flt = static_cast<double>(mask_int(v.bits, src_ty));
              } else {
                r.flt = v.flt;
              }
            } else {
              r = v;
            }
            break;
          }
          case IrOp::StructInit:
            r.kind = ValKind::Aggregate;
            for (ValueId oid : inst.operands) r.elems.push_back(vals[oid]);
            break;
          case IrOp::StructExtract:
            r = vals[inst.operands[0]].elems[inst.aux_index];
            break;
          case IrOp::EnumInit: {
            const TypeInfo &eti = types_.info(inst.type);
            if (eti.enum_payload_size == 0) {
              r.kind = ValKind::Int;
              r.bits = inst.aux_index;
            } else {
              r.kind = ValKind::Aggregate;
              Val tag;
              tag.kind = ValKind::Int;
              tag.bits = inst.aux_index;
              r.elems.push_back(tag);
              for (ValueId oid : inst.operands) r.elems.push_back(vals[oid]);
            }
            break;
          }
          case IrOp::EnumTag: {
            const Val &ev = vals[inst.operands[0]];
            r.kind = ValKind::Int;
            r.bits = (ev.kind == ValKind::Aggregate) ? ev.elems[0].bits : ev.bits;
            break;
          }
          case IrOp::EnumPayload: {
            uint32_t fidx = inst.aux_index & 0xFFFFu;
            r = vals[inst.operands[0]].elems[fidx + 1];
            break;
          }
          case IrOp::CallDirect: {
            auto fit = funcs_.find(inst.callee_name);
            if (fit == funcs_.end() || fit->second->is_extern) {
              set_trap(TrapKind::UnsupportedOp, "cannot interpret extern call " + inst.callee_name);
              break;
            }
            std::vector<Val> cargs;
            for (ValueId oid : inst.operands) cargs.push_back(vals[oid]);
            Val cerr;
            bool cthrew = false;
            r = exec_func(*fit->second, cargs, &cerr, &cthrew);
            break;
          }
          case IrOp::CallThrowing: {
            auto fit = funcs_.find(inst.callee_name);
            if (fit == funcs_.end() || fit->second->is_extern) {
              set_trap(TrapKind::UnsupportedOp, "cannot interpret extern throwing call");
              break;
            }
            bool has_ret = (inst.aux_index != 0);
            size_t arg_start = has_ret ? 2 : 1;
            std::vector<Val> cargs;
            for (size_t ai = arg_start; ai < inst.operands.size(); ++ai) {
              cargs.push_back(vals[inst.operands[ai]]);
            }
            Val cerr;
            bool cthrew = false;
            Val cret = exec_func(*fit->second, cargs, &cerr, &cthrew);
            if (cthrew) {
              Val *ep = resolve_addr(stack, vals[inst.operands[0]]);
              if (ep) *ep = cerr;
            } else if (has_ret) {
              Val *rp = resolve_addr(stack, vals[inst.operands[1]]);
              if (rp) *rp = cret;
            }
            r.kind = ValKind::Bool;
            r.bits = cthrew ? 1 : 0;
            break;
          }
          case IrOp::AssertCheck:
            if (vals[inst.operands[0]].bits == 0) {
              set_trap(TrapKind::AssertFailed, "assertion failed");
            }
            break;
          case IrOp::WeakLoad: {
            Val *p = resolve_addr(stack, vals[inst.operands[0]]);
            r = p ? *p : Val{};
            break;
          }
          case IrOp::WeakStore: {
            Val *p = resolve_addr(stack, vals[inst.operands[0]]);
            if (p) *p = vals[inst.operands[1]];
            break;
          }
          case IrOp::WeakDestroy: {
            Val *p = resolve_addr(stack, vals[inst.operands[0]]);
            if (p) *p = Val{};
            break;
          }
          case IrOp::StringLen:
          case IrOp::StrConcat:
          case IrOp::StrFromVal:
          case IrOp::StrEq:
          case IrOp::ArrayNew:
          case IrOp::ArrayCount:
          case IrOp::ArrayPush:
          case IrOp::ArrayElemPtr:
          case IrOp::ArrayPop:
          case IrOp::TaskGroupNew:
          case IrOp::TaskGroupAdd:
          case IrOp::TaskGroupWait:
          case IrOp::TaskGroupCancel:
          case IrOp::TaskGroupIsCancelled:
          case IrOp::TaskRun:
          case IrOp::MakeClosure:
          case IrOp::CallIndirect:
          case IrOp::CallVirtual:
          case IrOp::ContractReq:
          case IrOp::ContractEns:
          case IrOp::AssertMainActor:
          case IrOp::AssumeAxiom:
          case IrOp::BorrowBegin:
          case IrOp::BorrowEnd:
          case IrOp::Drop:
          case IrOp::PrintInt:
          case IrOp::PrintFloat:
          case IrOp::PrintStr:
            break;
          case IrOp::Ret: {
            --call_depth_;
            *threw = false;
            return inst.operands.empty() ? Val{} : vals[inst.operands[0]];
          }
          case IrOp::RetErr: {
            --call_depth_;
            *threw = true;
            *out_err = vals[inst.operands[0]];
            return Val{};
          }
          case IrOp::Br:
            bb = inst.target_bb;
            branched = true;
            break;
          case IrOp::CondBr:
            bb = (vals[inst.operands[0]].bits != 0) ? inst.target_bb : inst.else_bb;
            branched = true;
            break;
          case IrOp::Unreachable:
            set_trap(TrapKind::Unreachable, "executed unreachable instruction");
            break;
          default:
            set_trap(TrapKind::UnsupportedOp, "unsupported IR op in interpreter");
            break;
        }
        if (!res_.ok()) break;
        if (inst.result != kInvalidValue) vals[inst.result] = std::move(r);
        if (branched) break;
      }
      if (!res_.ok() || !branched) break;
    }
    --call_depth_;
    return Val{};
  }

  const IrModule &ir_;
  const TypeRegistry &types_;
  uint64_t max_steps_ = 500000;
  uint64_t steps_ = 0;
  uint64_t retain_ops_ = 0;
  uint64_t release_ops_ = 0;
  uint64_t live_objects_ = 0;
  uint32_t call_depth_ = 0;
  std::unordered_map<std::string, const IrFunction *> funcs_;
  std::vector<HeapObj> heap_;
  InterpResult res_;
};

}  // namespace

InterpResult interpret_ir(const IrModule &ir, const TypeRegistry &types,
                          const std::string &entry_link_name,
                          const std::vector<int64_t> &int_args,
                          uint64_t max_steps) {
  IrInterpreter interp(ir, types, max_steps);
  return interp.run(entry_link_name, int_args);
}

}  // namespace awl
