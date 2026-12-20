#include "BinaryHardener.h"

#include <llvm/IR/BasicBlock.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/GlobalVariable.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Transforms/Utils/Local.h>

#include <algorithm>
#include <cstdlib>
#include <iomanip>
#include <sstream>
#include <unordered_map>
#include <vector>

#if defined(__APPLE__)
#include <stdlib.h>
#endif

namespace awl {

namespace {

uint64_t mix64(uint64_t x) {
  x += 0x9e3779b97f4a7c15ull;
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
  return x ^ (x >> 31);
}

class Prng {
 public:
  explicit Prng(uint64_t seed) : state_(seed ? seed : 0x853c49e6748fea9bull) {}

  uint64_t next_u64() {
    state_ = mix64(state_ + 0x9e3779b97f4a7c15ull);
    return state_;
  }

  uint32_t next_u32() { return static_cast<uint32_t>(next_u64() >> 16); }

  std::string hex_tag(size_t nibbles = 12) {
    std::ostringstream oss;
    oss << std::hex << std::setfill('0') << std::setw(static_cast<int>(nibbles))
        << (next_u64() & ((nibbles >= 16) ? ~0ull : ((1ull << (nibbles * 4)) - 1ull)));
    return oss.str();
  }

 private:
  uint64_t state_;
};

uint64_t resolve_seed(uint64_t requested) {
  if (requested != 0) return requested;
  uint64_t rnd = 0;
#if defined(__APPLE__)
  arc4random_buf(&rnd, sizeof(rnd));
#else
  rnd = 0x243f6a8885a308d3ull;
#endif
  return rnd ? rnd : 0x243f6a8885a308d3ull;
}

bool is_objc_or_special_section(const llvm::GlobalVariable &gv) {
  if (!gv.hasSection()) return false;
  llvm::StringRef sec = gv.getSection();
  return sec.contains("__objc") || sec.contains("__DATA,__objc") ||
         sec.contains("__TEXT,__objc") || sec.contains("__mod_init") ||
         sec.contains("llvm.metadata");
}

bool is_protected_function(const llvm::Function &fn) {
  if (fn.isDeclaration() || fn.isIntrinsic()) return true;
  llvm::StringRef name = fn.getName();
  if (name == "main") return true;
  if (name.starts_with("\01-[") || name.starts_with("\01+[")) return true;
  if (name.starts_with("awl_harden_")) return true;
  return false;
}

// Emits a mathematically guaranteed 0 value that is opaque to static analyzers:
//   x = volatile load @awl_harden_opaque_seed
//   z = (x * (x + 1)) & 1   // product of two consecutive integers is ALWAYS even!
llvm::Value *emit_opaque_zero(llvm::IRBuilder<> &b, llvm::GlobalVariable *seed_gv,
                              llvm::Type *int_ty) {
  llvm::LLVMContext &ctx = b.getContext();
  llvm::Type *i64_ty = llvm::Type::getInt64Ty(ctx);
  llvm::Value *x = b.CreateLoad(i64_ty, seed_gv, /*isVolatile=*/true, "h.s");
  llvm::Value *x1 = b.CreateAdd(x, llvm::ConstantInt::get(i64_ty, 1));
  llvm::Value *prod = b.CreateMul(x, x1);
  llvm::Value *zero64 = b.CreateAnd(prod, llvm::ConstantInt::get(i64_ty, 1));
  if (int_ty == i64_ty) return zero64;
  return b.CreateTruncOrBitCast(zero64, int_ty);
}

// Emits a mathematically guaranteed TRUE (i1) opaque predicate:
//   ((x * (x + 1)) & 1) == 0
llvm::Value *emit_opaque_true(llvm::IRBuilder<> &b, llvm::GlobalVariable *seed_gv) {
  llvm::Type *i64_ty = llvm::Type::getInt64Ty(b.getContext());
  llvm::Value *z = emit_opaque_zero(b, seed_gv, i64_ty);
  return b.CreateICmpEQ(z, llvm::ConstantInt::get(i64_ty, 0));
}

// Layer 1: Compile-time ARX/SplitMix64 string encryption with O(1) cached decode.
void encrypt_string_literals(llvm::Module &mod, Prng &rng, HardenStats &stats) {
  llvm::LLVMContext &ctx = mod.getContext();
  llvm::Type *i64_ty = llvm::Type::getInt64Ty(ctx);
  llvm::Type *ptr_ty = llvm::PointerType::getUnqual(ctx);

  llvm::FunctionCallee decrypt_fn = mod.getOrInsertFunction(
      "awl_harden_decrypt_cached",
      llvm::FunctionType::get(ptr_ty, {ptr_ty, ptr_ty, i64_ty, i64_ty, i64_ty}, false));

  struct Candidate {
    llvm::GlobalVariable *gv;
    std::string plaintext;
  };
  std::vector<Candidate> candidates;

  for (llvm::GlobalVariable &gv : mod.globals()) {
    if (!gv.hasInitializer() || !gv.isConstant()) continue;
    if (is_objc_or_special_section(gv)) continue;
    llvm::StringRef name = gv.getName();
    // Encrypt Awl string literals, assert messages, and internal runtime class names.
    if (!name.starts_with("awl.str") && !name.starts_with("awl.assert") &&
        !name.starts_with("awl.cname")) {
      continue;
    }
    auto *cda = llvm::dyn_cast<llvm::ConstantDataSequential>(gv.getInitializer());
    if (!cda || !cda->isCString()) continue;
    std::string plain = cda->getAsCString().str();
    if (plain.empty()) continue;

    // Allow direct Instruction uses AND ConstantStruct uses (e.g. -O2-folded
    // `{ ptr @awl.str, i64 len }` String aggregates) whose users are Instructions.
    bool can_rewrite_all = true;
    for (llvm::User *u : gv.users()) {
      if (llvm::isa<llvm::Instruction>(u)) continue;
      if (auto *cs = llvm::dyn_cast<llvm::ConstantStruct>(u)) {
        for (llvm::User *cu : cs->users()) {
          if (!llvm::isa<llvm::Instruction>(cu)) {
            can_rewrite_all = false;
            break;
          }
        }
        if (can_rewrite_all) continue;
      }
      can_rewrite_all = false;
      break;
    }
    if (!can_rewrite_all) {
      // For static class name descriptors (awl.cname.*), replace plaintext class
      // name with an opaque short tag so type names don't leak in `strings`.
      if (name.starts_with("awl.cname")) {
        std::string masked = "T" + rng.hex_tag(6);
        llvm::Constant *arr = llvm::ConstantDataArray::getString(ctx, masked, true);
        auto *masked_gv = new llvm::GlobalVariable(
            mod, arr->getType(), true, llvm::GlobalValue::PrivateLinkage, arr,
            ".L.t." + rng.hex_tag(8));
        masked_gv->setUnnamedAddr(llvm::GlobalValue::UnnamedAddr::Global);
        gv.replaceAllUsesWith(masked_gv);
        gv.setInitializer(llvm::ConstantAggregateZero::get(gv.getValueType()));
        ++stats.strings_encrypted;
      }
      continue;
    }
    candidates.push_back(Candidate{&gv, std::move(plain)});
  }

  std::vector<llvm::GlobalVariable *> to_erase;
  for (const Candidate &c : candidates) {
    uint64_t key = rng.next_u64();
    uint64_t salt = rng.next_u64();
    const size_t len = c.plaintext.size();
    std::vector<uint8_t> enc(len);
    uint64_t st = mix64(key ^ salt);
    for (size_t i = 0; i < len; ++i) {
      if ((i & 7u) == 0u) {
        st = mix64(st ^ (static_cast<uint64_t>(i) + 0x243f6a8885a308d3ull));
      }
      uint8_t ks = static_cast<uint8_t>((st >> ((i & 7u) * 8u)) & 0xFFu);
      uint8_t rot = static_cast<uint8_t>(((i * 13u) ^ (key & 0xFFu)) & 0xFFu);
      enc[i] = static_cast<uint8_t>(static_cast<uint8_t>(c.plaintext[i]) ^ ks ^ rot);
    }

    llvm::Constant *enc_arr = llvm::ConstantDataArray::get(ctx, enc);
    auto *enc_gv = new llvm::GlobalVariable(
        mod, enc_arr->getType(), true, llvm::GlobalValue::PrivateLinkage, enc_arr,
        ".L.e." + rng.hex_tag(10));
    enc_gv->setAlignment(llvm::Align(1));

    auto *cache_gv = new llvm::GlobalVariable(
        mod, ptr_ty, false, llvm::GlobalValue::InternalLinkage,
        llvm::ConstantPointerNull::get(llvm::cast<llvm::PointerType>(ptr_ty)),
        ".L.c." + rng.hex_tag(10));
    cache_gv->setAlignment(llvm::Align(8));

    // Collect direct instruction uses and ConstantStruct-wrapped instruction uses.
    std::vector<llvm::Use *> direct_uses;
    std::vector<std::pair<llvm::ConstantStruct *, llvm::Use *>> agg_uses;
    for (llvm::Use &u : c.gv->uses()) {
      if (llvm::isa<llvm::Instruction>(u.getUser())) {
        direct_uses.push_back(&u);
      } else if (auto *cs = llvm::dyn_cast<llvm::ConstantStruct>(u.getUser())) {
        for (llvm::Use &cu : cs->uses()) {
          if (llvm::isa<llvm::Instruction>(cu.getUser())) {
            agg_uses.emplace_back(cs, &cu);
          }
        }
      }
    }

    auto make_decrypt_at = [&](llvm::Instruction *inst, llvm::Use *u) -> llvm::Value * {
      llvm::IRBuilder<> b(inst);
      if (auto *phi = llvm::dyn_cast<llvm::PHINode>(inst)) {
        llvm::BasicBlock *in_bb = phi->getIncomingBlock(*u);
        b.SetInsertPoint(in_bb->getTerminator());
      }
      return b.CreateCall(
          decrypt_fn,
          {cache_gv, enc_gv, llvm::ConstantInt::get(i64_ty, len),
           llvm::ConstantInt::get(i64_ty, key), llvm::ConstantInt::get(i64_ty, salt)},
          "h.str");
    };

    for (llvm::Use *u : direct_uses) {
      auto *inst = llvm::dyn_cast<llvm::Instruction>(u->getUser());
      if (!inst) continue;
      u->set(make_decrypt_at(inst, u));
    }

    for (auto &[cs, cu] : agg_uses) {
      auto *inst = llvm::dyn_cast<llvm::Instruction>(cu->getUser());
      if (!inst) continue;
      llvm::IRBuilder<> b(inst);
      if (auto *phi = llvm::dyn_cast<llvm::PHINode>(inst)) {
        llvm::BasicBlock *in_bb = phi->getIncomingBlock(*cu);
        b.SetInsertPoint(in_bb->getTerminator());
      }
      llvm::Value *dec = b.CreateCall(
          decrypt_fn,
          {cache_gv, enc_gv, llvm::ConstantInt::get(i64_ty, len),
           llvm::ConstantInt::get(i64_ty, key), llvm::ConstantInt::get(i64_ty, salt)},
          "h.str");
      llvm::Value *agg = llvm::PoisonValue::get(cs->getType());
      for (unsigned fi = 0; fi < cs->getNumOperands(); ++fi) {
        llvm::Value *fv = (cs->getOperand(fi) == c.gv) ? dec : cs->getOperand(fi);
        agg = b.CreateInsertValue(agg, fv, fi);
      }
      cu->set(agg);
    }

    c.gv->removeDeadConstantUsers();
    if (c.gv->use_empty()) {
      to_erase.push_back(c.gv);
    }
    ++stats.strings_encrypted;
  }

  for (llvm::GlobalVariable *dead : to_erase) {
    dead->eraseFromParent();
  }
}

// Layer 2: Overflow-safe Mixed Boolean-Arithmetic (MBA) on i32/i64 binary ops.
void apply_mba_transforms(llvm::Function &fn, llvm::GlobalVariable *seed_gv,
                          Prng &rng, int level, HardenStats &stats) {
  std::vector<llvm::BinaryOperator *> targets;
  for (llvm::Instruction &inst : llvm::instructions(fn)) {
    auto *bo = llvm::dyn_cast<llvm::BinaryOperator>(&inst);
    if (!bo) continue;
    llvm::Type *ty = bo->getType();
    if (!ty->isIntegerTy(32) && !ty->isIntegerTy(64)) continue;
    auto op = bo->getOpcode();
    if (op == llvm::Instruction::Add || op == llvm::Instruction::Sub ||
        op == llvm::Instruction::Xor) {
      targets.push_back(bo);
    }
  }

  const size_t max_per_fn = (level >= 3) ? 48u : (level == 2 ? 24u : 12u);
  size_t count = 0;
  for (llvm::BinaryOperator *bo : targets) {
    if (count >= max_per_fn) break;
    llvm::IRBuilder<> b(bo);
    llvm::Value *a = bo->getOperand(0);
    llvm::Value *c = bo->getOperand(1);
    llvm::Type *ty = bo->getType();
    llvm::Value *rep = nullptr;

    if (bo->getOpcode() == llvm::Instruction::Add) {
      if ((rng.next_u32() & 1u) == 0u) {
        // (a ^ c) + 2 * (a & c)  == a + c (mod 2^W, exact two's complement)
        llvm::Value *x = b.CreateXor(a, c);
        llvm::Value *an = b.CreateAnd(a, c);
        llvm::Value *sh = b.CreateShl(an, llvm::ConstantInt::get(ty, 1));
        rep = b.CreateAdd(x, sh);
      } else {
        // (a | c) + (a & c) == a + c
        llvm::Value *o = b.CreateOr(a, c);
        llvm::Value *an = b.CreateAnd(a, c);
        rep = b.CreateAdd(o, an);
      }
      // At level >= 2, add an opaque zero so constant-propagators cannot simplify.
      if (level >= 2 && (rng.next_u32() & 3u) == 0u) {
        llvm::Value *oz = emit_opaque_zero(b, seed_gv, ty);
        rep = b.CreateXor(rep, oz);
      }
    } else if (bo->getOpcode() == llvm::Instruction::Sub) {
      // (a ^ c) - 2 * (~a & c) == a - c (mod 2^W)
      llvm::Value *x = b.CreateXor(a, c);
      llvm::Value *na = b.CreateNot(a);
      llvm::Value *an = b.CreateAnd(na, c);
      llvm::Value *sh = b.CreateShl(an, llvm::ConstantInt::get(ty, 1));
      rep = b.CreateSub(x, sh);
    } else if (bo->getOpcode() == llvm::Instruction::Xor) {
      // (a | c) - (a & c) == a ^ c
      llvm::Value *o = b.CreateOr(a, c);
      llvm::Value *an = b.CreateAnd(a, c);
      rep = b.CreateSub(o, an);
    }

    if (rep) {
      bo->replaceAllUsesWith(rep);
      bo->eraseFromParent();
      ++count;
      ++stats.mba_ops_transformed;
    }
  }
}

// Layer 3: SSA-safe LLVM IR Control-Flow Flattening (CFF) + Opaque Predicates.
bool flatten_function(llvm::Function &fn, llvm::GlobalVariable *seed_gv,
                      Prng &rng, int level, HardenStats &stats) {
  // Skip tiny functions or functions with EH/indirectbr/inlineasm.
  if (fn.size() < 2) return false;
  for (llvm::BasicBlock &bb : fn) {
    if (bb.isEHPad()) return false;
    llvm::Instruction *term = bb.getTerminator();
    if (!term) return false;
    if (!llvm::isa<llvm::UncondBrInst>(term) &&
        !llvm::isa<llvm::CondBrInst>(term) &&
        !llvm::isa<llvm::ReturnInst>(term) &&
        !llvm::isa<llvm::UnreachableInst>(term) &&
        !llvm::isa<llvm::SwitchInst>(term)) {
      return false;
    }
    for (llvm::Instruction &inst : bb) {
      if (auto *cb = llvm::dyn_cast<llvm::CallBase>(&inst)) {
        if (cb->isInlineAsm()) return false;
      }
    }
  }

  // Only flatten functions that actually have at least one conditional/branching CFG
  // (or at level >= 2 with >= 2 blocks).
  llvm::BasicBlock &entry = fn.getEntryBlock();
  // Collect original non-entry blocks (plus split entry if needed).
  std::vector<llvm::BasicBlock *> orig_blocks;
  for (llvm::BasicBlock &bb : fn) {
    if (&bb != &entry) orig_blocks.push_back(&bb);
  }
  if (orig_blocks.empty()) return false;

  // Split entry block right after all static Allocas so all Allocas stay
  // permanently dominating every block in entry!
  auto first_it = entry.getFirstNonPHIOrDbgOrAlloca();
  llvm::Instruction *split_pt = (first_it != entry.end()) ? &*first_it : nullptr;
  // Ensure we skip past ALL entry allocas even if interleaved.
  for (auto it = entry.begin(); it != entry.end(); ++it) {
    if (llvm::isa<llvm::AllocaInst>(&*it)) {
      auto nxt = std::next(it);
      if (nxt != entry.end()) split_pt = &*nxt;
    }
  }
  if (split_pt && split_pt != entry.getTerminator()) {
    llvm::BasicBlock *entry_body = entry.splitBasicBlock(split_pt, "h.entry_body");
    orig_blocks.insert(orig_blocks.begin(), entry_body);
  } else if (auto *ebr = llvm::dyn_cast<llvm::CondBrInst>(entry.getTerminator())) {
    llvm::BasicBlock *entry_body = entry.splitBasicBlock(ebr, "h.entry_cond");
    orig_blocks.insert(orig_blocks.begin(), entry_body);
  }

  if (orig_blocks.size() < 2) return false;

  // Step A: Demote all PHI nodes and cross-block SSA values to entry-block stack
  // slots using LLVM's own verified utilities -> guarantees 100% valid dominance!
  std::vector<llvm::PHINode *> phis;
  for (llvm::BasicBlock &bb : fn) {
    for (llvm::Instruction &inst : bb) {
      if (auto *phi = llvm::dyn_cast<llvm::PHINode>(&inst)) {
        phis.push_back(phi);
      }
    }
  }
  for (llvm::PHINode *phi : phis) {
    llvm::DemotePHIToStack(phi, entry.getTerminator()->getIterator());
  }

  std::vector<llvm::Instruction *> escaping;
  for (llvm::BasicBlock &bb : fn) {
    if (&bb == &entry) continue;
    for (llvm::Instruction &inst : bb) {
      if (inst.getType()->isVoidTy() || llvm::isa<llvm::AllocaInst>(&inst)) continue;
      bool escapes = false;
      for (llvm::User *u : inst.users()) {
        auto *ui = llvm::dyn_cast<llvm::Instruction>(u);
        if (!ui || ui->getParent() != &bb) {
          escapes = true;
          break;
        }
      }
      if (escapes) escaping.push_back(&inst);
    }
  }
  for (llvm::Instruction *inst : escaping) {
    llvm::DemoteRegToStack(*inst, /*VolatileLoads=*/false,
                           entry.getTerminator()->getIterator());
  }

  // Step B: Assign unique randomized 32-bit state IDs to every flattened block.
  llvm::LLVMContext &ctx = fn.getContext();
  llvm::IntegerType *i32_ty = llvm::Type::getInt32Ty(ctx);
  std::unordered_map<llvm::BasicBlock *, uint32_t> state_id;
  std::unordered_set<uint32_t> used_ids;
  auto alloc_state_id = [&]() -> uint32_t {
    uint32_t id = 0;
    do {
      id = rng.next_u32();
    } while (id == 0 || used_ids.count(id));
    used_ids.insert(id);
    return id;
  };
  for (llvm::BasicBlock *bb : orig_blocks) {
    state_id[bb] = alloc_state_id();
  }

  // Determine the initial successor of `entry`.
  auto *entry_br = llvm::dyn_cast<llvm::UncondBrInst>(entry.getTerminator());
  if (!entry_br) return false;
  llvm::BasicBlock *first_bb = entry_br->getSuccessor();
  if (!state_id.count(first_bb)) return false;

  // Step C: Allocate state variable in `entry` and build central `dispatch` loop.
  llvm::IRBuilder<> eb(entry_br);
  llvm::AllocaInst *state_slot = eb.CreateAlloca(i32_ty, nullptr, "h.state");
  llvm::Value *init_oz = emit_opaque_zero(eb, seed_gv, i32_ty);
  llvm::Value *init_st = eb.CreateXor(
      llvm::ConstantInt::get(i32_ty, state_id[first_bb]), init_oz);
  eb.CreateStore(init_st, state_slot);

  llvm::BasicBlock *dispatch_bb = llvm::BasicBlock::Create(ctx, "h.disp", &fn);
  llvm::BasicBlock *default_bb = llvm::BasicBlock::Create(ctx, "h.def", &fn);

  entry_br->eraseFromParent();
  llvm::IRBuilder<> eb2(&entry);
  eb2.CreateBr(dispatch_bb);

  llvm::IRBuilder<> def_b(default_bb);
  def_b.CreateBr(dispatch_bb);

  llvm::IRBuilder<> disp_b(dispatch_bb);
  llvm::Value *cur_st = disp_b.CreateLoad(i32_ty, state_slot, "h.cur");
  // Mix with opaque zero so decompilers see a dynamic switch discriminator.
  llvm::Value *disp_oz = emit_opaque_zero(disp_b, seed_gv, i32_ty);
  llvm::Value *sw_val = disp_b.CreateXor(cur_st, disp_oz);
  llvm::SwitchInst *sw =
      disp_b.CreateSwitch(sw_val, default_bb, static_cast<unsigned>(orig_blocks.size() + 3));

  // Add cases in randomized order so physical layout != logical CFG order!
  std::vector<llvm::BasicBlock *> shuffled = orig_blocks;
  for (size_t i = shuffled.size(); i > 1; --i) {
    size_t j = rng.next_u64() % i;
    std::swap(shuffled[i - 1], shuffled[j]);
  }
  for (llvm::BasicBlock *bb : shuffled) {
    sw->addCase(llvm::ConstantInt::get(i32_ty, state_id[bb]), bb);
  }

  // At level >= 3, inject 2 unreachable decoy states with realistic MBA ops to
  // pollute static CFG recovery without ever executing at runtime.
  uint32_t decoy_id = 0;
  if (level >= 3) {
    for (int d = 0; d < 2; ++d) {
      uint32_t did = alloc_state_id();
      if (d == 0) decoy_id = did;
      llvm::BasicBlock *dbb = llvm::BasicBlock::Create(ctx, "h.decoy", &fn);
      llvm::IRBuilder<> db(dbb);
      llvm::Value *s = db.CreateLoad(i32_ty, state_slot);
      llvm::Value *m = db.CreateXor(s, llvm::ConstantInt::get(i32_ty, rng.next_u32()));
      llvm::Value *next_d = db.CreateAdd(m, emit_opaque_zero(db, seed_gv, i32_ty));
      db.CreateStore(next_d, state_slot);
      db.CreateBr(dispatch_bb);
      sw->addCase(llvm::ConstantInt::get(i32_ty, did), dbb);
    }
  } else {
    decoy_id = alloc_state_id();
  }

  // Step D: Rewrite terminators of all flattened blocks to jump back to `dispatch`.
  for (llvm::BasicBlock *bb : orig_blocks) {
    llvm::Instruction *term = bb->getTerminator();
    if (auto *ubr = llvm::dyn_cast<llvm::UncondBrInst>(term)) {
      llvm::IRBuilder<> tb(ubr);
      llvm::BasicBlock *dst = ubr->getSuccessor();
      if (!state_id.count(dst)) continue;
      llvm::Value *next_s = llvm::ConstantInt::get(i32_ty, state_id[dst]);
      if ((rng.next_u32() & 1u) == 0u) {
        next_s = tb.CreateXor(next_s, emit_opaque_zero(tb, seed_gv, i32_ty));
      }
      tb.CreateStore(next_s, state_slot);
      // Optional opaque bogus branch on unconditional transition!
      if (level >= 2 && (rng.next_u32() & 3u) == 0u) {
        llvm::BasicBlock *bogus = llvm::BasicBlock::Create(ctx, "h.bogus", &fn);
        llvm::IRBuilder<> bg(bogus);
        bg.CreateStore(llvm::ConstantInt::get(i32_ty, decoy_id), state_slot);
        bg.CreateBr(dispatch_bb);
        llvm::Value *always_true = emit_opaque_true(tb, seed_gv);
        tb.CreateCondBr(always_true, dispatch_bb, bogus);
        ++stats.opaque_branches_inserted;
      } else {
        tb.CreateBr(dispatch_bb);
      }
      ubr->eraseFromParent();
    } else if (auto *cbr = llvm::dyn_cast<llvm::CondBrInst>(term)) {
      llvm::IRBuilder<> tb(cbr);
      llvm::BasicBlock *tbb = cbr->getSuccessor(0);
      llvm::BasicBlock *fbb = cbr->getSuccessor(1);
      if (!state_id.count(tbb) || !state_id.count(fbb)) continue;
      llvm::Value *sel = tb.CreateSelect(
          cbr->getCondition(),
          llvm::ConstantInt::get(i32_ty, state_id[tbb]),
          llvm::ConstantInt::get(i32_ty, state_id[fbb]));
      sel = tb.CreateXor(sel, emit_opaque_zero(tb, seed_gv, i32_ty));
      tb.CreateStore(sel, state_slot);
      tb.CreateBr(dispatch_bb);
      cbr->eraseFromParent();
    } else if (auto *si = llvm::dyn_cast<llvm::SwitchInst>(term)) {
      bool all_mapped = state_id.count(si->getDefaultDest()) > 0;
      for (auto &c : si->cases()) {
        if (!state_id.count(c.getCaseSuccessor())) {
          all_mapped = false;
          break;
        }
      }
      if (!all_mapped) continue;
      llvm::IRBuilder<> tb(si);
      llvm::Value *cond = si->getCondition();
      llvm::Value *chosen = llvm::ConstantInt::get(i32_ty, state_id[si->getDefaultDest()]);
      for (auto &c : si->cases()) {
        llvm::Value *eq = tb.CreateICmpEQ(cond, c.getCaseValue());
        chosen = tb.CreateSelect(
            eq, llvm::ConstantInt::get(i32_ty, state_id[c.getCaseSuccessor()]), chosen);
      }
      tb.CreateStore(chosen, state_slot);
      tb.CreateBr(dispatch_bb);
      si->eraseFromParent();
    }
  }

  ++stats.functions_flattened;
  return true;
}

// Layer 4: Hide and rename internal Awl functions and descriptors.
void obfuscate_internal_symbols(llvm::Module &mod, const HardenOptions &opts,
                                Prng &rng, HardenStats &stats) {
  if (!opts.hide_internal_symbols) return;
  for (llvm::Function &fn : mod) {
    if (fn.isDeclaration() || fn.isIntrinsic()) continue;
    std::string name = fn.getName().str();
    if (name == "main" || opts.preserved_symbols.count(name)) continue;
    if (name.rfind("\01-[", 0) == 0 || name.rfind("\01+[", 0) == 0) continue;
    // Only hide internal Awl-mangled functions (preserve explicit @export C ABI symbols).
    bool is_internal_awl =
        name.rfind("awl_fn_", 0) == 0 || name.rfind("awl_m_", 0) == 0 ||
        name.rfind("awl_init_", 0) == 0 || name.rfind("awl_deinit_", 0) == 0 ||
        name.rfind("awl_user_deinit_", 0) == 0 || name.rfind("awl_spec_", 0) == 0 ||
        name.rfind("awl_clos_", 0) == 0 || name.rfind("awl_thunk_", 0) == 0 ||
        name == "awl_user_main";
    if (!is_internal_awl) continue;
    fn.setLinkage(llvm::GlobalValue::InternalLinkage);
    fn.setName("_h_" + rng.hex_tag(12));
    ++stats.symbols_obfuscated;
  }

  for (llvm::GlobalVariable &gv : mod.globals()) {
    if (gv.isDeclaration() || is_objc_or_special_section(gv)) continue;
    llvm::StringRef name = gv.getName();
    if (name.starts_with("awl.desc.") || name.starts_with("awl.vtable.")) {
      gv.setLinkage(llvm::GlobalValue::InternalLinkage);
      gv.setName(".L.g." + rng.hex_tag(10));
      ++stats.symbols_obfuscated;
    }
  }
}

// Layer 5: Inject runtime guard initializer at entry of `main`.
void inject_runtime_guard(llvm::Module &mod, bool enable_anti_debug,
                          HardenStats &stats) {
  llvm::Function *main_fn = mod.getFunction("main");
  if (!main_fn || main_fn->isDeclaration() || main_fn->empty()) return;
  llvm::LLVMContext &ctx = mod.getContext();
  llvm::Type *void_ty = llvm::Type::getVoidTy(ctx);
  llvm::Type *i32_ty = llvm::Type::getInt32Ty(ctx);
  llvm::FunctionCallee guard_fn = mod.getOrInsertFunction(
      "awl_harden_init_guard", llvm::FunctionType::get(void_ty, {i32_ty}, false));
  llvm::IRBuilder<> b(&main_fn->getEntryBlock(),
                      main_fn->getEntryBlock().getFirstInsertionPt());
  b.CreateCall(guard_fn, {llvm::ConstantInt::get(i32_ty, enable_anti_debug ? 1 : 0)});
  stats.anti_debug_injected = enable_anti_debug;
}

}  // namespace

bool harden_llvm_module(llvm::Module &mod, const HardenOptions &opts,
                        DiagnosticEngine &diags, HardenStats *stats_out) {
  HardenStats stats;
  if (opts.level <= 0 && !opts.anti_debug) {
    if (stats_out) *stats_out = stats;
    return true;
  }

  Prng rng(resolve_seed(opts.seed));
  llvm::LLVMContext &ctx = mod.getContext();
  llvm::Type *i64_ty = llvm::Type::getInt64Ty(ctx);

  llvm::GlobalVariable *seed_gv = mod.getGlobalVariable("awl_harden_opaque_seed");
  if (!seed_gv) {
    seed_gv = new llvm::GlobalVariable(
        mod, i64_ty, /*isConstant=*/false, llvm::GlobalValue::ExternalLinkage,
        nullptr, "awl_harden_opaque_seed");
  }

  // Layer 1: Compile-time string encryption.
  if (opts.level >= 1) {
    encrypt_string_literals(mod, rng, stats);
  }

  // Layers 2 & 3: MBA arithmetic + SSA-safe Control-Flow Flattening + Opaque Predicates.
  std::vector<llvm::Function *> user_fns;
  for (llvm::Function &fn : mod) {
    if (!is_protected_function(fn)) user_fns.push_back(&fn);
  }
  for (llvm::Function *fn : user_fns) {
    if (opts.level >= 1) {
      apply_mba_transforms(*fn, seed_gv, rng, opts.level, stats);
    }
    if (opts.level >= 2) {
      flatten_function(*fn, seed_gv, rng, opts.level, stats);
    }
  }

  // Layer 4: Hide & obfuscate internal Awl symbols.
  if (opts.level >= 1) {
    obfuscate_internal_symbols(mod, opts, rng, stats);
  }

  // Layer 5: Initialize opaque seed (and opt-in anti-debug guard) at `main` entry.
  inject_runtime_guard(mod, opts.anti_debug || opts.level >= 3, stats);

  // Mandatory LLVM IR verification gate: NEVER emit malformed hardened IR!
  std::string verify_err;
  llvm::raw_string_ostream verify_os(verify_err);
  if (llvm::verifyModule(mod, &verify_os)) {
    verify_os.flush();
    diags.error("CG0006", SourceSpan{},
                "internal compiler error: BinaryHardener produced invalid LLVM IR:\n" +
                    verify_err);
    return false;
  }

  if (stats_out) *stats_out = stats;
  return true;
}

}  // namespace awl
