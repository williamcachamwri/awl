# 09. Formal Verification Semantics

## 9.1 Progressive Verification Model

Awl separates two explicit modes so ordinary application developers are never
forced to write formal proofs for UI glue code:

1. **Safe mode (default)**: Enforces static type safety, definite
   initialization, ownership/borrow safety, and deterministic runtime traps on
   integer overflow, division by zero, and out-of-bounds indexing.
2. **Verified mode (`verified func`)**: Requires static discharge of all proof
   obligations generated from contracts, loop invariants, termination measures,
   arithmetic safety, division-by-zero freedom, and bounds safety.

Failed obligations in a `verified func` are hard compilation errors. Awl MUST
never silently downgrade a `verified func` to unverified execution.

## 9.2 Contract Syntax and Semantics

```text
verified func divide(a: UInt32, b: UInt32) -> UInt32
    requires b != 0
    ensures result == a / b
{
    return a / b
}
```

- `requires P`: Precondition assumed at callee entry and proved by every
  verified caller at every call site.
- `ensures Q`: Postcondition proved at every return edge of the callee; may
  refer to `result` and parameter entry values (`old(x)` for `inout`).
- `invariant I`: Inductive loop invariant proved on loop entry and preserved
  across every loop back-edge.
- `decreases M`: Well-founded non-negative integer measure proved strictly
  decreasing across loop iterations or recursive calls.
- `assert P`: Proof obligation at a program point; once discharged, `P` joins
  the known path condition.
- `assume P`: Permitted ONLY inside `unsafe { ... }`; recorded explicitly in
  the verification axiom ledger and reported by `awl-verify`.

## 9.3 Verification Condition (VC) Pipeline on Awl IR

Informed by the Rattle audit (`docs/audit/rattle-verification.md`), Awl splits
structural memory safety from pure value verification:

1. Awl IR Verifier checks SSA, CFG, and type invariants.
2. Ownership & Borrow Analyzer discharges aliasing, move, and lifetime rules.
3. VC Generator lowers `verified` Awl IR into per-path first-order logic VCs
   cut at loop headers and control-flow joins (keeping VC size linear in CFG
   edges rather than exponential in paths).
4. Independent C++20 Decision Engine discharges linear integer arithmetic,
   congruence/equality, bit-width bounds, and propositional obligations under
   strict step/memory budgets (producing concrete counterexamples when a goal
   fails).

## 9.4 Trusted Computing Base (TCB) and Boundaries

Awl documents every unverified boundary explicitly:

- **Inside TCB**: Awl frontend -> Awl IR lowering, Awl IR Verifier, C++ VC
  Generator, C++ Decision Engine, and any `assume` axioms inside `unsafe`.
- **Unverified below Awl IR**: LLVM IR lowering, LLVM optimization passes,
  ARM64 codegen, Mach-O linker, Apple OS kernel, and CPU hardware. Using LLVM
  does NOT confer formally verified machine code.
- **Foreign code**: C functions, Objective-C methods, AppKit, UIKit, and
  Foundation are unverified foreign trust boundaries. Verifying an Awl caller
  checks caller-side boundary obligations only; it never proves correctness of
  Apple frameworks.
- **Caching rule**: Final verification (`--verify-cold` or release CI) never
  skips checking on mutable incremental cache hits; incremental proof caching
  keys on full SHA-256 of IR + contracts + axioms + checker binary hash.
