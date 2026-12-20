# Awl

Awl is an independently compiled native programming language for Apple Silicon
(`macOS` and `iOS`) application development.

- Source extension: `.awl`
- Compiler executable: `awlc`
- Developer toolchain executable: `awl`
- Implementation languages: C++20 (compiler & tooling), C17 (modular runtime),
  Objective-C++ (public-ABI Apple runtime bridge)
- Production toolchain: zero Rust, zero Zig, zero `swiftc` transpilation;
  dynamically linked against pinned LLVM 23.1.7 (`libLLVM` + `libclang`)

## Verified Capabilities (v0.1.0-alpha)

All items below are built, executed, and verified on Apple M1 macOS 27.2.1:

- **End-to-end native compilation (`awlc`)**: Source manager (strict UTF-8/NUL
  checks), 16-byte token lexer, bounded Pratt/RD parser (depth cap 256),
  interned type registry, local bidirectional semantic analyzer (no exponential
  constraint solver), flow-sensitive ownership checker, independent C++20
  formal verification engine, typed SSA Awl IR with verifier and sound
  optimizer, and LLVM 23.1.7 ARM64 Mach-O code generator.
- **Deterministic safety & ownership**: Checked overflow/div-zero/shift runtime
  traps in safe mode; static rejection of uninitialized reads, use-after-move,
  double-move, loop-carried moves, conflicting `inout` aliases, and escaping
  borrowed `noncopyable` values.
- **Progressive formal verification (`verified func`)**: Independent zero-Rust
  C++20 VC engine proving `requires`/`ensures`, path-sensitive branches,
  division-by-zero freedom, and overflow freedom while rejecting intentionally
  false theorems without silent downgrade.
- **Native Apple interoperability**: `libclang`-backed Apple SDK importer
  verified live against `MacOSX27.0.sdk` (`Foundation/NSString.h` including
  categories), public-API-only `libobjc.A.dylib` bridge, bidirectional C <-> Awl
  and Objective-C <-> Awl ARM64 ABI tests, and a compiled native AppKit window
  probe (`examples/appkit-window/main.awl`) with zero Swift runtime linkage.
- **Developer CLI (`awl`)**: `version`, `doctor`, `init`, `check`, `verify`,
  `build`, `run`, `clean`.
- **Sanitizers & Fuzzing**: 10/10 CTest suites passing under Debug, Release,
  ASan+UBSan, plus multithreaded atomic ARC under ThreadSanitizer and 5,000
  clean coverage-guided `libFuzzer` + ASan/UBSan runs.

## Building and Testing

```bash
cmake --preset macos-arm64-release
cmake --build --preset release
ctest --preset release --output-on-failure
```

## Tracking Matrices and Audits

- Upstream audits (21 deliverables): `docs/audit/`
- Language specification (draft v0.1): `specification/`
- Implementation status & gaps: `docs/development/implementation-matrix.md`
- Formal verification boundaries: `docs/development/verification-matrix.md`
- Reproducible Swift 6.4 vs Awl benchmarks: `docs/performance/performance-matrix.md`
- Security threat model & matrix: `docs/audit/security-model.md`, `docs/security/security-matrix.md`
- Commit accounting (toward 1,000+ genuine commits): `scripts/audit-history`

## License

Apache License 2.0 with LLVM Exceptions. See `LICENSE` and `docs/audit/licensing.md`.
