# Audited Upstream Revisions

All upstream repositories audited for Awl architecture and weakness analysis
are pinned to exact commit hashes inspected on 2026-12-20 via sparse partial
checkouts outside the Awl repository tree.

| Repository | Verified URL | Pinned Commit Hash | Primary License (Verified from Tree) | Audit Role |
|---|---|---|---|---|
| `swift` | https://github.com/swiftlang/swift | `d828c4d43f63ca39dce42da24aff90e949a22a9c` | Apache-2.0 WITH Runtime-Library-Exception | Frontend, Sema/CSSolver, SIL, Runtime, Concurrency, ABI, ClangImporter |
| `swift-syntax` | https://github.com/swiftlang/swift-syntax | `6a7b5285c994a1aeed7c247c7d00f01ea04597a3` | Apache-2.0 WITH Runtime-Library-Exception | Syntax tree representation and parser design |
| `swift-evolution` | https://github.com/swiftlang/swift-evolution | `3c8384861f424df9d9b5ad27793cfd4a84fddcc9` | Apache-2.0 WITH Runtime-Library-Exception | Ownership (SE-0377, SE-0390), typed throws (SE-0413), concurrency (SE-0304, SE-0306, SE-0414) |
| `swift-package-manager` | https://github.com/swiftlang/swift-package-manager | `715a52ca38a3e499ec8f44b9eca327704faaeb1a` | Apache-2.0 WITH Runtime-Library-Exception | Build planning, package graph, dependency invalidation |
| `objc4` | https://github.com/apple-oss-distributions/objc4 | `fb265098298302243cd7eeaa1f63f0ba7786dd9a` | APSL-2.0 (`APPLE_LICENSE`) | Objective-C runtime public API vs private layout boundaries, ARM64 messaging, ARC/weak/autorelease |
| `rattle` | https://github.com/anthropics/rattle | `3237c1496bb7566637d2bacf51c67d8c984d4e56` | Apache-2.0 (`LICENSE`, `NOTICE`) | MIR formal semantics, contracts, AnTT proof kernel, borrow checking, dependency and TCB audit |
| `llvm-project` | https://github.com/llvm/llvm-project | `0cd4f3c715ff6b9b2c99662a260d93347678c216` | Apache-2.0 WITH LLVM-exception (`LICENSE.TXT`) | ARM64 Darwin ABI, Mach-O emission, IR Verifier, ObjCARC passes, Clang ObjC ABI & AST |

## Host Reference Toolchain (Measured Locally)

- Apple Swift `6.4` (`swiftlang-6.4.0.23.5 clang-2100.3.23.3`) - baseline compiler
- Apple Clang `21.0.0` (`clang-2100.3.23.3`) - host C/C++/ObjC++ compiler
- Xcode `27.0` (`27A5209h`), SDKs `MacOSX27.0.sdk`, `iPhoneOS27.0.sdk`, `iPhoneSimulator27.0.sdk`
- Homebrew LLVM `23.1.7` (`Apache-2.0 WITH LLVM-exception`) - pinned backend and `libclang` SDK importer toolchain

## Policy

No upstream source files or Git commits are imported into the Awl repository
history. Any future third-party dependency integration must update
`docs/audit/licensing.md` and pass dependency review.
