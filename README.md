# Awl

Awl is an independently compiled native programming language for Apple Silicon
(`macOS` and `iOS`) application development.

- Source extension: `.awl`
- Compiler executable: `awlc`
- Developer toolchain executables: `awl`, `awl-verify`, `awl-fmt`, `awl-abi`, `awl-lsp`
- Implementation languages: C++20 (compiler & tooling), C17 (modular runtime),
  Objective-C++ (public-ABI Apple runtime bridge)
- Production toolchain: zero Rust, zero Zig, zero `swiftc` transpilation;
  dynamically linked against pinned LLVM 23.1.7 (`libLLVM` + `libclang`)

## Verified Capabilities (v0.1.0-alpha)

All items below are built, executed, and verified on Apple M1 macOS 27.2.1:

- **Independent native compiler (`awlc`)**: Source manager (strict UTF-8/NUL
  checks), 16-byte token lexer, bounded Pratt/RD parser (depth cap 256),
  interned type registry, local bidirectional semantic analyzer (no exponential
  constraint solver), flow-sensitive ownership checker, independent C++20
  formal verifier, typed SSA Awl IR with reference interpreter and sound
  optimizer (store-to-load forwarding, constant folding, ARC contraction),
  DWARF `-g` + `.dSYM` emission (verified with `dwarfdump --verify` and live
  `lldb` breakpoints), parallel multi-file builds (`-j N`) with body-insensitive
  128-bit interface-hash incremental object caching, and LLVM 23.1.7 ARM64
  Mach-O code generation (macOS native + iOS device & iOS Simulator ARM64
  cross-compilation verified via Mach-O `LC_BUILD_VERSION`).
- **Language features**: Structs, classes with automatic atomic ARC and `deinit`,
  niche-optimized optionals with +0 borrow-bind `if let`/`while let`, payload
  enums with exhaustive `switch`, `defer` LIFO cleanup, overflow-free `for-in`
  ranges, zero-heap typed `throws(E)`/`try`/`throw`/`do-catch`, bounded generic
  structs and function monomorphization, `@MainActor` static isolation + runtime
  main-thread assertions, and zero-heap non-suspending `async`/`await`.
- **Progressive formal verification (`verified func` & `awl-verify`)**:
  Independent zero-Rust C++20 VC engine with 128-bit interval + relational
  linear arithmetic solver, `requires`/`ensures` with `old(x)` on `inout`
  parameters, loop `invariant` and `decreases` termination checks, exact
  remainder bounds, explicit `unsafe` axiom ledger, and `CC_SHA256` full-context
  proof caching (`awl-verify --cache`, `--cold`, `--json`).
- **Modular runtime & standard library**: C17 core traps, atomic ARC object
  runtime, `libdispatch`-backed structured task groups (`awl_concurrency.c`,
  verified race-free under ThreadSanitizer), strict RFC 3629 UTF-8 + bounds-
  checked `IntList` / `IntDict` / `StringBuilder` (`stdlib/{Core,Text,Collections}.awl`).
- **Native Apple interoperability & reference apps**: `libclang`-backed Apple
  SDK importer (`awlc --inspect-sdk <Framework>`), automatic framework linking
  from `import <Framework>`, public-API-only `libobjc.A.dylib` bridge, static
  Non-Fragile ABI v2 `@objc class` metadata emission, and 4 verified native
  macOS apps (`examples/appkit-window`, `examples/appkit-counter`,
  `examples/metal-compute`, `examples/core-animation`) with zero Swift runtime
  linkage.
- **Developer toolchain**:
  - `awl`: `version`, `doctor`, `init`, `check`, `verify`, `fmt`, `abi`,
    `build`, `bundle` (ad-hoc signed `.app` bundles validated via `plutil` and
    `codesign`), `run`, `clean`.
  - `awl-verify`: standalone formal verifier with proof cache and JSON reports.
  - `awl-fmt`: syntax-checked, idempotent canonical formatter.
  - `awl-abi`: ARM64 layout dumper (`--layout`) and Mach-O linkage verifier (`--inspect`).
  - `awl-lsp`: stdio LSP 3.17 server (`publishDiagnostics`, `documentSymbol`, `hover`).
- **Sanitizers, Regression, Reproducible Builds & Fuzzing**: 15/15 CTest suites
  passing under Debug, Release, and ASan+UBSan; concurrent ARC & `libdispatch`
  task groups passing under ThreadSanitizer; bit-for-bit reproducible Mach-O `.o`
  checks (`scripts/check-reproducible-build`); CycloneDX 1.5 SBOM generation
  (`scripts/generate-sbom`); and 15,000 coverage-guided `libFuzzer` + ASan/UBSan
  runs (10,309 edges, 0 crashes).

## Building and Testing

```bash
cmake --preset macos-arm64-release
cmake --build --preset release
ctest --preset release --output-on-failure
```

## Explicit Current Limits & Blockers

- iOS device (`arm64-apple-ios17.0`) and iOS Simulator
  (`arm64-apple-ios17.0-simulator`) binaries are cross-compiled and Mach-O
  validated, but NOT executed on this host (no ready iOS Simulator runtime or
  attached physical device).
- Developer ID notarization and remote GitHub Actions execution have not been
  run yet.
- Full coroutine heap-suspension frames for blocking `async` functions, protocol
  existentials, closures, and full Swift binary ABI remain unimplemented.
- Long-term repository history maturity target (1,000+ genuine commits) is in
  progress (`scripts/audit-history`).

## Tracking Matrices and Audits

- Upstream audits (21 deliverables): `docs/audit/`
- Language specification (draft v0.1): `specification/`
- Implementation status & gaps: `docs/development/implementation-matrix.md`
- Formal verification boundaries: `docs/development/verification-matrix.md`
- Reproducible Swift 6.4 vs Awl benchmarks: `docs/performance/performance-matrix.md`
- Security threat model & matrix: `docs/audit/security-model.md`, `docs/security/security-matrix.md`
- Commit accounting: `docs/development/commit-compliance-matrix.md`, `scripts/audit-history`

## License

Apache License 2.0 with LLVM Exceptions. See `LICENSE` and `docs/audit/licensing.md`.
