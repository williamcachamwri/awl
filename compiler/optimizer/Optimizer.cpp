#include "Optimizer.h"

#include <limits>
#include <unordered_map>

namespace awl {

namespace {

bool checked_add_i64(int64_t a, int64_t b, int64_t &out) {
  return !__builtin_add_overflow(a, b, &out);
}
bool checked_sub_i64(int64_t a, int64_t b, int64_t &out) {
  return !__builtin_sub_overflow(a, b, &out);
}
bool checked_mul_i64(int64_t a, int64_t b, int64_t &out) {
  return !__builtin_mul_overflow(a, b, &out);
}

bool fold_function(IrFunction &fn, const TypeRegistry &types, OptStats &stats) {
  std::unordered_map<ValueId, uint64_t> int_consts;
  std::unordered_map<ValueId, bool> bool_consts;
  bool changed = false;

  for (IrBlock &bb : fn.blocks) {
    for (IrInst &inst : bb.insts) {
      if (inst.op == IrOp::ConstInt && inst.result != kInvalidValue) {
        int_consts[inst.result] = inst.int_imm;
        continue;
      }
      if (inst.op == IrOp::ConstBool && inst.result != kInvalidValue) {
        bool_consts[inst.result] = inst.bool_imm;
        continue;
      }
      if (inst.operands.size() == 2 && inst.result != kInvalidValue &&
          int_consts.count(inst.operands[0]) && int_consts.count(inst.operands[1])) {
        uint64_t a = int_consts[inst.operands[0]];
        uint64_t b = int_consts[inst.operands[1]];
        TypeId operand_ty = fn.value_types[inst.operands[0]];

        // Only fold 64-bit signed/unsigned arithmetic when guaranteed trap-free!
        if (operand_ty == types.i64_ty()) {
          int64_t sa = static_cast<int64_t>(a);
          int64_t sb = static_cast<int64_t>(b);
          int64_t sr = 0;
          bool folded_int = false;
          bool folded_bool = false;
          bool br = false;
          switch (inst.op) {
            case IrOp::AddChecked: folded_int = checked_add_i64(sa, sb, sr); break;
            case IrOp::SubChecked: folded_int = checked_sub_i64(sa, sb, sr); break;
            case IrOp::MulChecked: folded_int = checked_mul_i64(sa, sb, sr); break;
            case IrOp::AddWrap: sr = static_cast<int64_t>(a + b); folded_int = true; break;
            case IrOp::SubWrap: sr = static_cast<int64_t>(a - b); folded_int = true; break;
            case IrOp::MulWrap: sr = static_cast<int64_t>(a * b); folded_int = true; break;
            case IrOp::DivChecked:
              if (sb != 0 && !(sa == std::numeric_limits<int64_t>::min() && sb == -1)) {
                sr = sa / sb;
                folded_int = true;
              }
              break;
            case IrOp::CmpEq: br = (sa == sb); folded_bool = true; break;
            case IrOp::CmpNe: br = (sa != sb); folded_bool = true; break;
            case IrOp::CmpLt: br = (sa < sb); folded_bool = true; break;
            case IrOp::CmpLe: br = (sa <= sb); folded_bool = true; break;
            case IrOp::CmpGt: br = (sa > sb); folded_bool = true; break;
            case IrOp::CmpGe: br = (sa >= sb); folded_bool = true; break;
            default: break;
          }
          if (folded_int) {
            inst.op = IrOp::ConstInt;
            inst.int_imm = static_cast<uint64_t>(sr);
            inst.operands.clear();
            int_consts[inst.result] = inst.int_imm;
            ++stats.constants_folded;
            changed = true;
          } else if (folded_bool) {
            inst.op = IrOp::ConstBool;
            inst.bool_imm = br;
            inst.operands.clear();
            bool_consts[inst.result] = br;
            ++stats.constants_folded;
            changed = true;
          }
        }
      }
    }
  }
  return changed;
}

void dce_function(IrFunction &fn, OptStats &stats) {
  bool removed_any = true;
  while (removed_any) {
    removed_any = false;
    std::vector<uint32_t> uses(fn.value_types.size(), 0);
    for (const IrBlock &bb : fn.blocks) {
      for (const IrInst &inst : bb.insts) {
        for (ValueId v : inst.operands) {
          if (v < uses.size()) ++uses[v];
        }
      }
    }
    for (IrBlock &bb : fn.blocks) {
      std::vector<IrInst> kept;
      kept.reserve(bb.insts.size());
      for (auto &inst : bb.insts) {
        if (!has_side_effects(inst.op) && inst.op != IrOp::Param &&
            inst.result != kInvalidValue && uses[inst.result] == 0) {
          ++stats.dead_insts_removed;
          removed_any = true;
          continue;
        }
        kept.push_back(std::move(inst));
      }
      bb.insts = std::move(kept);
    }
  }
}

}  // namespace

OptStats optimize_ir(IrModule &ir, const TypeRegistry &types,
                     DiagnosticEngine &diags) {
  OptStats stats;
  for (IrFunction &fn : ir.functions) {
    if (fn.is_extern) continue;
    fold_function(fn, types, stats);
    dce_function(fn, stats);
  }
  verify_ir(ir, types, diags);
  return stats;
}

}  // namespace awl
