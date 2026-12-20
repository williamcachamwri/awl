# Implementation Matrix

Status vocabulary (never treat as interchangeable):
`Not started` | `Researching` | `Specified` | `Implemented` | `Tested` | `Benchmarked` | `Verified` | `Blocked` | `Release-ready`

| Feature | Specification | Implementation | Upstream Reference | Positive Tests | Negative Tests | Security Notes | Performance | Limitations | Status |
|---|---|---|---|---|---|---|---|---|---|
| Environment & build discovery | `docs/development/environment.md` | N/A | Local host | Live probes run | libFuzzer/sim blockers recorded | No secrets captured | N/A | No physical iOS device, no Developer ID cert | Tested |
| Commit validation & accounting | `docs/development/commit-policy.md` | `scripts/check-commits`, `scripts/audit-history` | N/A | 2 staged valid cases | 5 invalid cases rejected | Rejects scopes/empty/AI trailers | <50ms | Cannot prove commit semantics alone | Tested |
| Upstream source audits | `docs/audit/*` | N/A | 7 pinned repos | N/A | N/A | Threat & license extraction | N/A | Sparse checkouts; unreviewed dirs listed in `coverage.md` | Researching |
| Swift 6.4 performance baselines | `benchmarks/README.md` | `benchmarks/swift-baseline/` | Local `swiftc` 6.4 | Pending | N/A | Untrusted input excluded | Pending | Host M1 8 GiB RAM | Researching |
| Language specification (v0.1) | `specification/` | Pending | Audited repos | Pending | Pending | Undefined behavior bounds required | N/A | Core subset first | Not started |
| Source manager & diagnostics | `specification/01-lexical.md` | `compiler/source/`, `compiler/diagnostics/` | Swift `SourceManager` | Pending | Pending | Bounded file size & UTF-8 checks | Pending | Pending Milestone 1 | Not started |
| Lexer & parser & AST | `specification/01-lexical.md`, `02-syntax.md` | `compiler/lexer/`, `compiler/parser/`, `compiler/ast/` | SwiftParser | Pending | Pending | Nesting depth & token budgets | Pending | Pending Milestone 1 | Not started |
| Semantic analysis & type system | `specification/03-types.md` | `compiler/sema/`, `compiler/types/` | Swift Sema | Pending | Pending | Bounded recursion & instantiation | Pending | Pending Milestone 2 | Not started |
| Awl IR & verifier & optimizer | `specification/06-ir.md` | `compiler/ir/`, `compiler/optimizer/` | Swift SIL / Rattle MIR | Pending | Pending | Reject malformed IR | Pending | Pending Milestone 1-3 | Not started |
| Native LLVM ARM64 codegen | `specification/07-abi.md` | `compiler/codegen/` | LLVM 23 AArch64 | Pending | Pending | LLVM IR verifier enabled | Pending | Pending Milestone 1 | Not started |
| Ownership, borrowing, lifetimes | `specification/04-ownership.md` | `compiler/ownership/`, `compiler/lifetime/` | Rattle / Rust Polonius / SE-0390 | Pending | Pending | Prevents UAF / double-move / alias UB | Pending | Pending Milestone 3 | Not started |
| Modular C runtime & ARC | `docs/architecture/runtime.md` | `runtime/` | `objc4`, Swift runtime | Pending | Pending | ASan/UBSan/TSan validation | Pending | Pending Milestone 3 | Not started |
| Objective-C ABI & SDK interop | `specification/08-objc-interop.md` | `compiler/interop/` | `objc4`, Clang `CGObjCMac` | Pending | Pending | Public runtime APIs only | Pending | Pending Milestone 4 | Not started |
| Formal verification engine | `specification/09-verification.md` | `compiler/verification/` | Rattle MIR + AnTT concepts | Pending | Pending | Independent C++ checker, zero false accepts | Pending | Pending Milestone 5 | Not started |
| Concurrency & MainActor | `specification/10-concurrency.md` | `compiler/sema/`, `runtime/` | Swift Concurrency / libdispatch | Pending | Pending | Data-race freedom != deadlock freedom | Pending | Pending Milestone 6 | Not started |
| Standard library | `specification/11-stdlib.md` | `stdlib/` | Foundation / Swift stdlib | Pending | Pending | Checked indexing & UTF-8 | Pending | Pending Milestone 6 | Not started |
| Developer toolchain (`awl`, `awl-fmt`, `awl-lsp`) | `docs/architecture/tooling.md` | `tools/` | Compiler sema reuse | Pending | Pending | Safe path handling | Pending | Pending Milestone 6-7 | Not started |
| Reference native applications | `examples/` | `examples/` | AppKit / Foundation / Metal | Pending | Pending | Sandbox/SIP compatible | Pending | Pending Milestone 4-6 | Not started |
| Hardened CI/CD | `.github/workflows/` | `.github/workflows/` | GitHub Actions | Pending | Pending | Least-privilege, pinned SHAs | N/A | Local repo not pushed to GitHub | Not started |
