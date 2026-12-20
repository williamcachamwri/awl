# Rattle Dependency Graph and Rust-Free Path Audit

- Repository: `https://github.com/anthropics/rattle`
- Pinned commit: `3237c1496bb7566637d2bacf51c67d8c984d4e56`

## 1. Audited Build and Runtime Dependency Graph

Source evidence: `rattle/MODULE.bazel`, `rattle/BUILD.bazel`,
`rattle/compiler/cli/rattle/BUILD.bazel`, `rattle/compiler/antt-facade/BUILD.bazel`,
`antt/Cargo.toml`, `x86-model/README.md`.

```text
Host Requirement: x86-64 Linux, AVX2, >=16-32 GiB RAM, >=100 GB disk
 ├── Bazel / Bazelisk (rattle/MODULE.bazel)
 │    ├── rules_cc 0.2.18 (gcc)
 │    ├── rules_rust 0.74.0 (Rust nightly 2026-08-15 / 1.99, edition 2024, ld.bfd)
 │    ├── bazel_skylib 1.9.0, platforms 1.1.0, rules_shell 0.8.0
 │    └── Local repos: @antt_src (../antt), @call_table, @x86_model (../x86-model)
 ├── Cargo + rustup (x86_64-unknown-linux-musl)
 │    └── antt/Cargo.toml (4 external crates + transitives)
 │         ├── libc 0.2 (Linux MAP_FIXED_NORESERVE / MADV_POPULATE_WRITE / prctl)
 │         ├── num-bigint 0.4.6
 │         ├── serde_json 1.0.150
 │         └── mimalloc 0.1.52
 ├── rattle CLI binary (compiler/cli/rattle/BUILD.bazel)
 │    ├── Self-hosted .rt compiler crates
 │    ├── compiler/antt -> compiler/antt-facade (53 .rs files, ~140 extern "Rust" axioms)
 │    └── Statically linked musl
 └── x86-model
      ├── AnTT model (consumed by backend proofs)
      └── Lean 4.33/4.35 (elan + lake, x86-64 Linux >= 6.7)
```

## 2. Reuse Classification Matrix

| Rattle Component | Classification | Reason |
|---|---|---|
| `rattle/compiler/syntax/` (non-recursive heap-stack LL parser, flat AST, lazy body parse) | Adapt / Reimplement in C++ | Clean fit for fast incremental `awlc` parsing; zero Rust required |
| `rattle/compiler/borrowck/` (two-tier flow-insensitive + cold path-sensitive origin-flow) | Reimplement in C++ | Avoids heavy Datalog engine while handling realistic borrow patterns |
| `rattle/compiler/body/` + `mir/` (structured IR + explicit strict/wrapping arithmetic) | Adapt / Reimplement in C++ | Ideal substrate for Awl IR |
| `rattle/compiler/interpreter/` (MIR oracle) | Reimplement in C++ | Enables differential testing and safe const-eval |
| `rattle/compiler/proving/` (ownership vs value VC separation, join-cut linear VCs) | Reimplement in C++ | Matches progressive verification without requiring cubical HoTT |
| `antt/kernels/` (`Door::exchange` minimal-kernel wire boundary) | Research reference / Concept reuse | Good TCB boundary design, but implementation is Linux-only Rust |
| `antt/crates/*` (~1.12M LOC cubical proof assistant + `.oantt` cache) | Research reference only | Unmaintained Rust nightly, high RAM (14-21.5 GiB), documented cache soundness holes |
| `rattle/compiler/backend/*` & `x86-model/` | Research reference only | x86-64 Linux ELF only; incompatible with Apple Silicon ARM64 Mach-O |

## 3. Legitimate Rust-Free Production Toolchain Path

Reusing Rattle code directly violates Awl's zero-Rust requirement, macOS/ARM64
host and target requirements, and 8 GiB developer machine memory envelope.
Therefore:

1. **Zero Rattle or Rust code is compiled, linked, or invoked by `awlc` or `awl`.**
2. **Independent C++20 implementation**: Awl implements its own C++20 frontend,
   typed SSA Awl IR, two-tier borrow checker, IR verifier, and progressive VC
   checker.
3. **Independent correctness evidence**: Translating or reimplementing designs
   from Rattle inherits **zero** formal guarantees automatically. Every Awl
   component establishes its own evidence via unit tests, negative soundness
   tests (intentionally false contracts/proofs), differential MIR-interpreter
   testing, ASan/UBSan/TSan runs, and libFuzzer targets.
