#include "Optimizer.h"

#include <limits>
#include <unordered_map>
#include <unordered_set>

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

void replace_uses(IrFunction &fn,
                  const std::unordered_map<ValueId, ValueId> &repl) {
  if (repl.empty()) return;
  auto resolve = [&](ValueId v) -> ValueId {
    uint32_t hops = 0;
    while (hops < 32) {
      auto it = repl.find(v);
      if (it == repl.end() || it->second == v) break;
      v = it->second;
      ++hops;
    }
    return v;
  };
  for (IrBlock &bb : fn.blocks) {
    for (IrInst &inst : bb.insts) {
      for (ValueId &op : inst.operands) op = resolve(op);
    }
  }
}

// Identifies local Alloca slots whose address never escapes (not passed as
// inout / error slot / FieldPtr). Only non-escaping allocas participate in
// intra-block store-to-load forwarding so aliasing is impossible.
std::unordered_set<ValueId> find_non_escaping_allocas(const IrFunction &fn) {
  std::unordered_set<ValueId> allocas;
  for (const IrBlock &bb : fn.blocks) {
    for (const IrInst &inst : bb.insts) {
      if (inst.op == IrOp::Alloca && inst.result != kInvalidValue) {
        allocas.insert(inst.result);
      }
    }
  }
  for (const IrBlock &bb : fn.blocks) {
    for (const IrInst &inst : bb.insts) {
      if (inst.op == IrOp::Load) continue;
      if (inst.op == IrOp::Store) {
        // Operand 0 is destination address; operand 1 would be value escape.
        if (inst.operands.size() >= 2) allocas.erase(inst.operands[1]);
        continue;
      }
      for (ValueId op : inst.operands) allocas.erase(op);
    }
  }
  return allocas;
}

bool forward_loads_in_function(IrFunction &fn, OptStats &stats) {
  auto safe_allocas = find_non_escaping_allocas(fn);
  if (safe_allocas.empty()) return false;

  std::unordered_map<ValueId, ValueId> repl;
  for (const IrBlock &bb : fn.blocks) {
    std::unordered_map<ValueId, ValueId> known_slot_val;
    for (const IrInst &inst : bb.insts) {
      if (inst.op == IrOp::Store && inst.operands.size() == 2) {
        ValueId addr = inst.operands[0];
        if (safe_allocas.count(addr)) {
          known_slot_val[addr] = inst.operands[1];
        }
      } else if (inst.op == IrOp::Load && inst.operands.size() == 1 &&
                 inst.result != kInvalidValue) {
        ValueId addr = inst.operands[0];
        auto it = known_slot_val.find(addr);
        if (it != known_slot_val.end() &&
            fn.value_types[it->second] == fn.value_types[inst.result]) {
          repl[inst.result] = it->second;
          ++stats.loads_forwarded;
        }
      }
    }
  }
  if (repl.empty()) return false;
  replace_uses(fn, repl);
  return true;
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
      if (inst.op == IrOp::CondBr && inst.operands.size() == 1) {
        auto bit = bool_consts.find(inst.operands[0]);
        if (bit != bool_consts.end()) {
          inst.op = IrOp::Br;
          inst.target_bb = bit->second ? inst.target_bb : inst.else_bb;
          inst.else_bb = kInvalidBlock;
          inst.operands.clear();
          ++stats.branches_folded;
          changed = true;
          continue;
        }
      }
      if (inst.op == IrOp::LogNot && inst.operands.size() == 1 &&
          inst.result != kInvalidValue) {
        auto bit = bool_consts.find(inst.operands[0]);
        if (bit != bool_consts.end()) {
          inst.op = IrOp::ConstBool;
          inst.bool_imm = !bit->second;
          inst.operands.clear();
          bool_consts[inst.result] = inst.bool_imm;
          ++stats.constants_folded;
          changed = true;
          continue;
        }
      }
      if (inst.operands.size() == 2 && inst.result != kInvalidValue &&
          int_consts.count(inst.operands[0]) && int_consts.count(inst.operands[1])) {
        uint64_t a = int_consts[inst.operands[0]];
        uint64_t b = int_consts[inst.operands[1]];
        TypeId operand_ty = fn.value_types[inst.operands[0]];

        // Only fold 64-bit signed arithmetic when guaranteed trap-free!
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

// Sound ARC optimization pass (Specification Section 4.4):
// 1. Eliminate retain/release on provably null values (ConstNull / WrapNiche(null)).
// 2. Contract intra-block retain(%x) ... release(%x) pairs when no intervening
//    instruction can release any reference, invoke arbitrary code, or store
//    into an ARC slot.
bool contract_arc_function(IrFunction &fn, const TypeRegistry &types,
                           OptStats &stats) {
  std::unordered_set<ValueId> known_null;
  std::unordered_map<ValueId, ValueId> canonical;
  for (const IrBlock &bb : fn.blocks) {
    for (const IrInst &inst : bb.insts) {
      if (inst.result == kInvalidValue) continue;
      if (inst.op == IrOp::ConstNull) {
        known_null.insert(inst.result);
      } else if ((inst.op == IrOp::WrapNiche || inst.op == IrOp::UnwrapNiche ||
                  inst.op == IrOp::MoveVal) &&
                 inst.operands.size() == 1) {
        ValueId root = inst.operands[0];
        auto cit = canonical.find(root);
        if (cit != canonical.end()) root = cit->second;
        canonical[inst.result] = root;
        if (known_null.count(root)) known_null.insert(inst.result);
      }
    }
  }

  auto root_val = [&](ValueId v) -> ValueId {
    auto it = canonical.find(v);
    return it != canonical.end() ? it->second : v;
  };

  bool changed = false;
  for (IrBlock &bb : fn.blocks) {
    std::vector<bool> erase(bb.insts.size(), false);

    // 1. Remove retain/release of known ConstNull (exact no-op in awl_runtime).
    for (size_t i = 0; i < bb.insts.size(); ++i) {
      const IrInst &inst = bb.insts[i];
      if ((inst.op == IrOp::Retain || inst.op == IrOp::Release) &&
          inst.operands.size() == 1 && known_null.count(inst.operands[0])) {
        erase[i] = true;
        ++stats.arc_null_ops_removed;
        changed = true;
      }
    }

    // 2. Intra-block retain/release pair contraction across pure/read-only gaps.
    for (size_t i = 0; i < bb.insts.size(); ++i) {
      if (erase[i] || bb.insts[i].op != IrOp::Retain ||
          bb.insts[i].operands.size() != 1) {
        continue;
      }
      ValueId target = root_val(bb.insts[i].operands[0]);
      for (size_t j = i + 1; j < bb.insts.size(); ++j) {
        if (erase[j]) continue;
        const IrInst &cur = bb.insts[j];
        if (cur.op == IrOp::Release && cur.operands.size() == 1 &&
            root_val(cur.operands[0]) == target) {
          erase[i] = true;
          erase[j] = true;
          ++stats.arc_pairs_contracted;
          changed = true;
          break;
        }
        // Conservative barrier: any call, release, or ARC store could observe
        // destructor timing or drop an alias.
        if (cur.op == IrOp::Release || cur.op == IrOp::CallDirect ||
            cur.op == IrOp::CallExtern || cur.op == IrOp::CallThrowing ||
            cur.op == IrOp::CallVirtual || cur.op == IrOp::CallIndirect ||
            cur.op == IrOp::AssertCheck || cur.op == IrOp::AssertMainActor ||
            cur.op == IrOp::WeakStore || cur.op == IrOp::WeakLoad ||
            cur.op == IrOp::WeakDestroy || cur.op == IrOp::ArrayNew ||
            cur.op == IrOp::ArrayPush || cur.op == IrOp::ArrayPop ||
            cur.op == IrOp::TaskGroupNew || cur.op == IrOp::TaskGroupAdd ||
            cur.op == IrOp::TaskGroupWait || cur.op == IrOp::TaskGroupCancel ||
            cur.op == IrOp::TaskRun ||
            (cur.op == IrOp::Store && types.is_awl_refcounted(cur.type))) {
          break;
        }
      }
    }

    if (changed) {
      std::vector<IrInst> kept;
      kept.reserve(bb.insts.size());
      for (size_t i = 0; i < bb.insts.size(); ++i) {
        if (!erase[i]) kept.push_back(std::move(bb.insts[i]));
      }
      bb.insts = std::move(kept);
    }
  }
  return changed;
}

bool merge_single_pred_blocks(IrFunction &fn) {
  if (fn.blocks.size() <= 1) return false;
  // Compute reachability from entry block 0.
  std::vector<uint8_t> reach(fn.blocks.size(), 0);
  std::vector<BlockId> work = {0};
  reach[0] = 1;
  while (!work.empty()) {
    BlockId b = work.back();
    work.pop_back();
    if (fn.blocks[b].insts.empty()) continue;
    const IrInst &term = fn.blocks[b].insts.back();
    auto push = [&](BlockId t) {
      if (t < fn.blocks.size() && !reach[t]) {
        reach[t] = 1;
        work.push_back(t);
      }
    };
    if (term.op == IrOp::Br) push(term.target_bb);
    else if (term.op == IrOp::CondBr) {
      push(term.target_bb);
      push(term.else_bb);
    }
  }

  std::vector<uint32_t> preds(fn.blocks.size(), 0);
  for (size_t i = 0; i < fn.blocks.size(); ++i) {
    if (!reach[i] || fn.blocks[i].insts.empty()) continue;
    const IrInst &term = fn.blocks[i].insts.back();
    if (term.op == IrOp::Br && term.target_bb < preds.size()) {
      ++preds[term.target_bb];
    } else if (term.op == IrOp::CondBr) {
      if (term.target_bb < preds.size()) ++preds[term.target_bb];
      if (term.else_bb < preds.size()) ++preds[term.else_bb];
    }
  }

  bool changed = false;
  for (size_t i = 0; i < fn.blocks.size(); ++i) {
    if (!reach[i] || fn.blocks[i].insts.empty()) continue;
    while (!fn.blocks[i].insts.empty() && fn.blocks[i].insts.back().op == IrOp::Br) {
      BlockId succ = fn.blocks[i].insts.back().target_bb;
      if (succ == 0 || succ == i || succ >= fn.blocks.size() || !reach[succ] ||
          preds[succ] != 1) {
        break;
      }
      fn.blocks[i].insts.pop_back();
      for (auto &inst : fn.blocks[succ].insts) {
        fn.blocks[i].insts.push_back(std::move(inst));
      }
      // Leave a minimal unreachable stub so existing BlockIds remain valid.
      IrInst stub;
      stub.op = IrOp::Unreachable;
      fn.blocks[succ].insts.clear();
      fn.blocks[succ].insts.push_back(stub);
      reach[succ] = 0;
      changed = true;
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
    for (int iter = 0; iter < 4; ++iter) {
      bool progress = false;
      progress |= forward_loads_in_function(fn, stats);
      progress |= fold_function(fn, types, stats);
      progress |= merge_single_pred_blocks(fn);
      progress |= contract_arc_function(fn, types, stats);
      dce_function(fn, stats);
      if (!progress) break;
    }
  }
  verify_ir(ir, types, diags);
  return stats;
}

}  // namespace awl
