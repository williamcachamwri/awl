# Rattle Formal Verification and AnTT Audit

- Repository: `https://github.com/anthropics/rattle`
- Pinned commit: `3237c1496bb7566637d2bacf51c67d8c984d4e56`

## 1. Contract Model and Verification Condition Split

Source evidence:
- `rattle/compiler/proving/statements/README.md` (L3-18, L115-139)
- `rattle/compiler/proving/derivation/README.md` (L3-10, L76)
- `rattle/compiler/proving/proof-terms/README.md` (L104-382)
- `rattle/logic/checker/README.md` (L3-10)
- `rattle/logic/guarantees/src/Verified.antt` (L50-58)
- `rattle/logic/semantics/README.md` (L1-121)

Key findings:
- Every function's contract (`requires`, `ensures`, `total`, `limited_to`, ghost invariants) lowers onto MIR formal semantics.
- Ownership/borrow typing derivations are generated separately from pure mathematical value proof obligations (`NAME-needs` + step-by-step `known` records cut at control-flow joins/loops to keep proof term size linear).
- Mutable borrows use ghost final values (`.old` / `.new`) rather than prophecies (`logic/README.md` L37).
- Final whole-program theorem (`IsVerified`) is stated purely over MIR semantics (`Verified.antt` L50-58), insulating final claims from bugs in intermediate separation logic.

## 2. AnTT Kernel and Trusted Computing Base

Source evidence:
- `antt/README.md` (L3-15, L87), `antt/Cargo.toml` (L72-75, L142-147)
- `antt/kernels/judge/src/{door,code,raw,native,lib}.rs` (23,174 LOC Rust)
- `antt/kernels/proved/src/{lib,census}.rs` & `proved/kernel/src/{lib,admit}.rs` (20,751 LOC Rust across 4 crates)
- `antt/crates/antt-elab/` (647,237 LOC), `antt-tactics/src/ours.rs` (L34-35), `antt-core/src/lib.rs` (L38-39, L121-125, L243-245)
- `rattle/docs/THREAT_MODEL.md` (L15-67), `rattle/docs/THREAT_MODEL_DETAILS.md` (L19-392)

Key findings:
- Dual-kernel architecture behind a uniform binary wire protocol (`Door::exchange`): fast bytecode-VM kernel (`antt-judge`) and slower Lean/Aeneas-translated kernel (`antt-proved`, Linux-only; Lean model proof not published in repo).
- 18 of 24 `antt/` crates enforce `#![forbid(unsafe_code)]`; 6 crates use `unsafe` (`antt-appendvec`, `antt-process-sys`, `antt-judge`, `antt-values`, `antt-proved-store`, `antt-proved`), relying on Linux `MAP_FIXED_NORESERVE` / `MADV_DONTNEED` / `MADV_POPULATE_WRITE`.
- Full Rattle TCB still includes: AnTT (`~1.17M` LOC Rust), `rattle` frontend (`syntax` -> `lower`, `const_eval`), MIR/Linux/x86-model formal specs, bootstrap chain, musl, Bazel caches, and ~140 unchecked `extern "Rust"` axioms (`compiler/antt/src/facade.rt`) in the shipped `rattle` binary.

## 3. Documented Soundness Holes (Direct Evidence from Rattle Docs)

1. **Incremental `.oantt` cache bypass** (`THREAT_MODEL_DETAILS.md` L387, `antt-elab/src/artifact.rs` L7-9, L192-199): Over half of all false statements AnTT accepted entered through stale/mixed cache artifacts; cache hits skip parsing, elaboration, AND kernel rechecking.
2. **Unreviewed AI-written kernel/elaborator** (`THREAT_MODEL.md` L21, `THREAT_MODEL_DETAILS.md` L385-386): No human line-by-line review; >=5 historical kernel soundness bugs (>=4 proofs of false) and >130 elaborator bugs reaching trunk.
3. **Inferred axiom instability** (`THREAT_MODEL.md` L54, `THREAT_MODEL_DETAILS.md` L388): Tactics/implicits inside axioms produced false verdicts even under Bazel.
4. **Unproven classical axioms** (`antt-elab/prelude/Axiom.antt` L16-29, `THREAT_MODEL_DETAILS.md` L86): `lem` and `ac` are unproven consistent with the Cartesian cubical model (which refutes LEM).
5. **Resource-exhaustion vacuity** (`THREAT_MODEL.md` L15, `THREAT_MODEL_DETAILS.md` L21-34): Stack, heap, type-depth, or table overflow satisfies any `ensures`/`total` contract vacuously.
6. **FFI trust drop** (`compiler/backend/abi/ffi/README.md` L1-176, `THREAT_MODEL_DETAILS.md` L77): Foreign `extern "C"` / `extern "Rust"` calls become unchecked axioms and void binary refinement proofs.
7. **Unproved mode has zero guarantees** (`README.md` L83, `THREAT_MODEL_DETAILS.md` L350-363): Memory corruption bugs exist in `--unproved` safe code.

## 4. Awl Verification Strategy (C++ Independent Implementation)

Awl MUST NOT import AnTT or copy its `.oantt` cache trust model. Instead:

1. **Safe mode always enforces runtime-and-static memory safety** (definite initialization, borrow checking, checked arithmetic traps, bounds checks) without requiring proofs for UI code.
2. **Progressive `verified` mode in pure C++20**:
   - Separate structural ownership/borrow checks on Awl IR from pure first-order value VCs cut at control-flow joins/loops.
   - Discharge VCs via an independent, small, audited C++20 VC generator + arithmetic/linear-inequality/congruence decision engine (with explicit fuel/step bounds and optional Z3 cross-check isolated from TCB claims).
   - Never trust incremental proof caches on final verification unless the complete proof context (IR hash + contracts + axioms + checker build hash) matches, and support `--verify-cold` full recheck.
   - Explicitly report every unverified boundary (Awl IR -> LLVM IR -> ARM64 machine code, and every C/Objective-C/Apple SDK foreign call) in verification output.
3. **Soundness validation**: Maintain a mandatory negative verification test suite of intentionally false theorems, contradictory contracts, overflow cases, out-of-bounds cases, and malformed proofs; zero false accepts permitted.
