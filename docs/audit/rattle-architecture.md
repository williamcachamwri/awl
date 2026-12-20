# Rattle Architecture Audit

- Repository: `https://github.com/anthropics/rattle`
- Pinned commit: `3237c1496bb7566637d2bacf51c67d8c984d4e56`
- License: Apache-2.0 (`LICENSE`, `NOTICE`)
- Review status: Architecture, entry points, interfaces, docs, and TCB inspected on sparse checkout; bulk backend/proving implementation and `third_party/` symlink targets explicitly marked unreviewed in `docs/audit/coverage.md`.

## 1. Frontend and Syntax

Source evidence:
- `rattle/compiler/syntax/README.md` (L1-30)
- `rattle/compiler/syntax/src/parser.rt` (L68-118)
- `rattle/docs/MACROS.md` (L1-54)

Key findings:
- Hand-written top-down, non-backtracking, non-recursive parser using an explicit heap task stack (`parser/tasks.rt`), preventing stack overflow on deeply nested inputs.
- Two-phase body parsing: `parse_file` parses item headers and skips function bodies; `parse_body` parses bodies lazily on demand.
- Flat packed AST (`Vec<Node>`) with typed views for cache locality.
- Declarative macros only (`macro_rules!` on token buffers); no procedural macros (`rattle/docs/GUIDE.md` L277).

Awl design decision:
- Adopt flat packed AST arena storage, non-backtracking parsing, explicit depth bounds, and deferred/lazy body parsing for fast incremental and LSP workflows.

## 2. Type System, Generics, and Ownership

Source evidence:
- `rattle/docs/GUIDE.md` (L195-285), `rattle/docs/REFERENCE.md` (L397-515)
- `rattle/compiler/types/README.md` (L1-40), `rattle/compiler/traits/src/lib.rt` (L4-54), `rattle/compiler/typeck/src/lib.rt` (L6-8)
- `rattle/compiler/borrowck/src/lib.rt` (L67-385), `facts.rt` (L42-74), `origins.rt` (L19-151), `loans.rt` (L88-337)

Key findings:
- **Polonius check**: `polonius-engine` / Datalog is NOT present (`0` matches in `rattle/compiler/`). Instead, `rattle/compiler/borrowck/` implements a custom, non-recursive, two-tier origin-flow borrow checker:
  1. `Moves::run` (`moves.rt`) checks moves, linearity, pin immutability, and explicit drop flags.
  2. `Walk::run` (`walk.rt`) builds flat tables (`steps`, `accesses`, `labels`, `jumps`, `locals`, `places`, `loans`) and `Origin`/`Flow` edges (`origins.rt`).
  3. `Loans::check` (`loans.rt` L302-311) applies fast filters (`is_brief`, `is_last_reborrow`), runs a fast flow-insensitive origin-flow check (`wide.rt` + `threats.rt`), and falls back to path-sensitive analysis (`Loans::follow_by_path` L317-337 -> `loans/paths.rt`) only on conflicts.
  - Unreviewed gap: `borrowck/src/loans/paths.rt` is a symlink into excluded `rattle/third_party/rust/`.
- Unified index-table type representation; single-pass `typeck::check` ignores lifetimes during type unification, keeping type checking decoupled from borrow checking.
- Explicit witness-passing generics (optional monomorphization as optimization) with hard `--max-type-depth` (default 128).
- Panics abort (`SIGILL`, no unwinding); no unsized DST types (`&[T]` and `&dyn T` are explicit 2-word structs).

Awl design decision:
- Reimplement the two-tier flow-insensitive + cold path-sensitive origin-flow borrow checker and flat MIR move/drop-flag checker in C++20 on Awl IR, decoupled from local bidirectional type checking.

## 3. Typed Bodies, MIR, and Backends

Source evidence:
- `rattle/compiler/body/README.md` (L1-53), `rattle/compiler/lower/README.md` (L1-16)
- `rattle/compiler/mir/src/body.rt` (L29-68), `ty.rt` (L14-99)
- `rattle/compiler/interpreter/README.md` (L1-70)
- `rattle/compiler/backend/README.md` (L1-74), `codegen/{baseline,quick,optimizing}/README.md`

Key findings:
- Structured-control-flow MIR (`WithStorage`, `WithWitness`, `Cond`, `Switch`, `Block`, `Loop`, `Exit`, `Return`, `Abort`) with explicit arithmetic modes (`strict`, `wrapping`, `saturating`) and no lifetime/aliasing rules left in MIR.
- Seeded nondeterministic MIR interpreter (`rattle/compiler/interpreter/`) used for constant evaluation and backend differential testing.
- All three backends (`baseline`, `quick`, `optimizing`) target **x86-64-v3 Linux ELF only** (`README.md` L87, `rattle/README.md` L25). The O3 backend reserves 7 GiB virtual address space per worker thread (`optimizing/README.md` L19) - unsuitable for 8 GiB Apple Silicon developer machines.

Awl design decision:
- Adopt structured Awl IR with explicit checked vs wrapping arithmetic and a small C++ MIR/IR interpreter for constant evaluation and differential testing.
- Reject Rattle's x86-64 Linux backends; use LLVM 23 AArch64 Mach-O backend for Apple Silicon macOS/iOS targets.
