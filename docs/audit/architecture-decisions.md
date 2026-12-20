# Architecture Decision Records (ADRs)

Every decision below is grounded in Milestone 0 environment discovery, the four
upstream source audits (`swift`, `objc4`, `rattle`, `llvm-project`), and live
Apple Swift 6.4 baseline measurements.

## ADR-001: C++20 Compiler Linked Dynamically to Pinned LLVM 23.1.7

- **Status**: Accepted
- **Context**: Awl forbids Rust, Zig, and `swiftc` transpilation in the
  production toolchain. The host is an 8 GiB Apple M1 with Homebrew LLVM 23.1.7
  providing `libLLVM.23.1.dylib` (shared mode), `libclang.dylib`, `FileCheck`,
  `clang-format`, `clang-tidy`, and `libFuzzer`.
- **Decision**: Implement `awlc` and `awl` in C++20 (C17 for low-level runtime,
  Objective-C++ only at Apple framework boundaries), linking dynamically to
  `libLLVM.23.1.dylib` and generating ARM64 Mach-O `.o` files directly via
  LLVM's `TargetMachine`, then linking via Xcode's `clang`/system `ld` against
  the discovered Apple SDK (`xcrun --show-sdk-path`).
- **Consequences**: Fast incremental C++ rebuilds on 8 GiB RAM, full access to
  LLVM's `ObjCARC*` passes, `AArch64` Darwin PCS lowering, `MachObjectWriter`,
  and DWARF debug generation without rewriting backend infrastructure.

## ADR-002: Single Non-Backtracking Frontend with Flat Arena AST

- **Status**: Accepted
- **Context**: Swift carries two diverging parsers (`lib/Parse` 29.6K LOC C++ +
  `SwiftParser` 20.4K LOC Swift) and debug stack-depth limits (`20`). Rattle
  (`rattle/compiler/syntax/`) demonstrates fast single-pass parsing into a flat
  packed node array with explicit depth caps and lazy body parsing.
- **Decision**: Build one C++20 recursive-descent + Pratt parser with fixed
  operator precedence (`specification/02-syntax.md`), hard depth limit `256`,
  16-byte compact tokens, interned 32-bit `SymbolId`/`TypeId`, and flat arena
  AST nodes shared across `awlc`, `awl-fmt`, and `awl-lsp`.

## ADR-003: Local Bidirectional Type Checking Without Global Backtracking

- **Status**: Accepted
- **Context**: Audited Swift `CSSolver.cpp` / `ConstraintSystem.cpp` still
  exhibits exponential growth on custom overloaded `+` chains in Swift 6.4
  (measured `149.4 ms` at `N=4` -> `2,587.9 ms` at `N=16`) and relies on 5
  hard kill switches + 10K LOC `CSApply.cpp` + double-solve `salvage()`.
- **Decision**: Use local bidirectional type checking (`specification/03-types.md`)
  with immediate contextual literal defaulting, exact arity/label candidate
  filtering, no implicit numeric conversions, bounded recursion (`128`), and
  immediate ambiguity errors instead of exponential disjunction search.

## ADR-004: Single Ownership-Aware SSA IR (`Awl IR`) with Mandatory Verifier

- **Status**: Accepted
- **Context**: Swift's dual OSSA / non-OSSA SIL split broke `ARCSequenceOpts`
  on OSSA and added >14K LOC of retrofitted move-only checkers; LLVM's
  `Verifier.cpp` checks syntax only, never ownership/memory/UB soundness.
- **Decision**: Maintain one typed SSA `Awl IR` representing checked vs
  wrapping arithmetic, moves, borrows, drops, ARC ops, foreign calls, and
  verification clauses (`specification/06-ir.md`), verified before and after
  passes, paired with a small C++ IR interpreter for constant evaluation and
  differential testing (inspired by `rattle/compiler/interpreter/`).

## ADR-005: Bounded Monomorphization + Explicit Opt-In Existentials

- **Status**: Accepted
- **Context**: Swift's `MetadataAllocator::Deallocate` leaks non-top metadata
  permanently (`Metadata.cpp:8861`), and `OpaqueExistentialContainer` imposes
  21.5x debug runtime overhead (`04_generics_existentials`: 309.98 ms vs 14.45 ms).
- **Decision**: Monomorphize generics up to instantiation depth `64` with
  canonical type-ID caching, require explicit `any P` for dynamic protocol
  dispatch (lowered to fat pointers `(data_ptr, vtable_ptr)` without mandatory
  VWT/metadata pools), and make reflection metadata opt-in.

## ADR-006: Public-API-Only Objective-C Interop & Clang-Backed SDK Importer

- **Status**: Accepted
- **Context**: `objc4` is APSL 2.0 (SaaS copyleft + patent termination) and
  enforces `checkIsKnownClass`; ARM64 `objc_msgSend(nil)` does not zero `sret`
  or release `ns_consumed`; Apple SDK headers require real Clang preprocessing
  and Darwin record layout.
- **Decision**: Never vendor `objc4` source; dynamically link `/usr/lib/libobjc.A.dylib`;
  emit Clang-compatible Non-Fragile ABI v2 Mach-O metadata for static `@objc`
  classes and `objc_allocateClassPair` for dynamic ones; emit mandatory ARM64
  nil-receiver guards for `sret`/`ns_consumed`; reuse `libclang` (expanding to
  embedded `clang::ASTContext` as needed) for Apple SDK declaration importing.

## ADR-007: Independent C++20 Progressive Verifier (Zero Rust / Zero AnTT)

- **Status**: Accepted
- **Context**: Audited `anthropics/rattle` (`3237c149`) is unmaintained Rust
  nightly + Bazel + Linux-only x86-64 with documented `.oantt` cache soundness
  holes and ~140 unchecked `extern "Rust"` axioms in `rattle`. However, its
  separation of structural ownership checking from join-cut pure value VCs is
  directly applicable.
- **Decision**: Reimplement Awl's two-tier origin-flow borrow checker and
  progressive `verified func` VC generator + bounded C++20 arithmetic/logic
  decision engine independently in C++20 (`specification/09-verification.md`),
  never skip checking on mutable incremental caches in cold verification, and
  validate soundness with mandatory false-proposition negative tests.

## ADR-008: Minimal Modular C17 Runtime + `libdispatch` Concurrency

- **Status**: Accepted
- **Context**: Swift's `DefaultActor` adds 96 bytes per actor and heap-allocates
  `ProcessOutOfLineJob` per wakeup; Swift startup pays heavy runtime metadata
  overhead.
- **Decision**: Keep Awl runtime modular in C17 (`awl-core`, `awl-object`,
  `awl-objc`, `awl-concurrency`) with zero static constructors, dead-stripped
  by the linker, backing `@MainActor` and structured tasks directly on Apple's
  `libdispatch` with intrusive actor queue nodes.

## ADR-009: Unified Incremental Build DAG with Interface-Hash Invalidation

- **Status**: Accepted
- **Context**: SwiftPM's flat module namespace (`ModuleAliasTracker.swift`) and
  multi-layer `BuildPlan` -> `SwiftDriver` -> `llbuild` pipeline showed 215.6 ms
  leaf edits and 539.7 ms shared-struct cascades on 20 tiny files.
- **Decision**: Scope module names by package from day one, separate private
  body hashes from public ABI interface hashes, and drive incremental rebuilds
  directly in `awl` without intermediate YAML manifest translation.
