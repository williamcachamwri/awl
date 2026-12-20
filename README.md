# Awl

**Awl** is an independently compiled native application programming language targeting Apple Silicon (`macOS`, `iOS`, and `iOS Simulator`), built to address measurable compiler, runtime, interoperability, and predictability weaknesses in Swift while preserving native Apple application development.

- **Status:** Early Alpha (`0.1.0-alpha`) — working end-to-end native compiler, runtime, verifier, standard library core, developer tools, and signed macOS `.app` bundling. **Not production-ready** (see [Current Limitations and Missing Features](#current-limitations-and-missing-features)).
- **Source extension:** `.awl`
- **Executables:** `awlc` (compiler), `awl` (CLI), `awl-verify` (formal verifier), `awl-fmt` (formatter), `awl-abi` (ABI/Mach-O inspector), `awl-lsp` (LSP 3.17 server)
- **Implementation stack:** Modern C++20 (compiler & tools, ~17.8k LOC), C17 (modular runtime), Objective-C++ (public-ABI `libobjc.A.dylib` bridge)
- **Toolchain constraints:** Zero Rust, zero Zig, zero `swiftc` transpilation, zero copied APSL `objc4` code. Dynamically linked against pinned LLVM/Clang `23.1.7` (`libLLVM`, `libclang`) and Apple platform frameworks.

---

## Design Principles

Awl combines selected engineering principles from three audited upstream ecosystems ([docs/audit/](docs/audit/)):

1. **Swift-inspired surface ergonomics — without exponential type checking:** Local bidirectional type inference, no global constraint backtracking, no implicit numeric conversions, deterministic overload rules, value types, classes, payload enums, typed errors, and bounded generics.
2. **Objective-C public ABI interoperability — without private runtime coupling:** `libclang`-backed Apple SDK header inspection, automatic framework linking from `import <Framework>`, static Non-Fragile ABI v2 `@objc class` metadata emission, and dynamic linkage strictly to Apple's public `/usr/lib/libobjc.A.dylib` entrypoints.
3. **Rattle-inspired ownership & progressive formal verification — without Rust dependencies:** Flow-sensitive ownership checking (`borrow`, `inout`, `move`, `noncopyable`) and an independent C++20 verification condition engine for `verified func` (`requires`, `ensures`, `old(x)`, `invariant`, `decreases`) with explicit trust boundaries and zero silent downgrades.

---

## Compiler Pipeline Architecture

```text
.awl source
  ├── SourceManager          (UTF-8/NUL validation, 64 MiB cap, O(log L) spans)
  ├── Lexer                  (compact 16-byte tokens, interned symbols)
  ├── Parser                 (Pratt + recursive descent, depth cap 256)
  ├── Ast                    (flat arena vectors)
  ├── Sema + TypeRegistry    (32-bit interned types, local bidirectional checking,
  │                           ARM64 layout, bounded generic monomorphization)
  ├── OwnershipChecker       (definite init, use-after-move, double-move,
  │                           inout aliasing, noncopyable borrow escape)
  ├── Verifier               (128-bit interval + relational linear solver,
  │                           old(x), loop havoc, decreases, explicit axiom ledger)
  ├── AwlIR + verify_ir      (typed SSA IR, mandatory IR verification,
  │                           reference IR interpreter for differential testing)
  ├── Optimizer              (store-to-load forwarding, overflow-preserving const fold,
  │                           branch/block folding, ARC null-op & intra-block contraction, DCE)
  ├── LlvmCodegen (LLVM 23)  (RPO block emission, checked overflow/div/shift traps,
  │                           DWARF v4 -g + dSYM, static Non-Fragile ObjC ABI v2)
  └── Platform Linker        (Apple clang/ld64 + -Wl,-dead_strip + Apple SDK frameworks)
```

---

## Verified Capabilities (`0.1.0-alpha`)

Every capability listed below is implemented, built, and verified on Apple Silicon (`Apple M1`, `macOS 27.2.1`, `Xcode 27.0 beta`, `MacOSX27.0.sdk`, `Homebrew LLVM 23.1.7`):

### Language & Compiler (`awlc`)
- **Types & declarations:** Primitives (`Bool`, `Int8`..`Int64`, `UInt8`..`UInt64`, `Float32`, `Float64`, `String`, `RawPointer`, `ObjCObject`), `struct`, `class` (automatic atomic ARC + `init`/`deinit`), niche-optimized `T?` optionals with +0 borrow-bind `if let`/`while let`, payload `enum` with exhaustive `switch`, `typealias`.
- **Control flow & errors:** `if`/`else`, `while`, overflow-free `for ... in` (`..<` and `...`), `break`/`continue`, LIFO `defer` cleanup, zero-heap typed `throws(E)` / `try` / `throw` / `do ... catch` (returned via `{ i1, RetTy }` + caller error slot).
- **Generics:** Bounded generic structs and function monomorphization with canonical instantiation cache and recursion depth cap (64).
- **Ownership & safety:** Checked integer arithmetic overflow, division-by-zero, signed `MIN / -1`, and invalid shift traps in safe mode; explicit wrapping arithmetic (`&+`, `&-`, `&*`); `unsafe { ... }` blocks required for `extern` calls and `assume` axioms; static ownership errors `O0001`–`O0006`.
- **Concurrency:** Static `@MainActor` isolation (`S0029`, inherited onto `@MainActor class`/`struct` methods and `init`) + entry runtime check `awl_assert_main_actor()`, static `async`/`await` enforcement (`S0030`) with zero-heap lowering for non-suspending `async` calls, and Apple `libdispatch`-backed structured task groups (`runtime/awl_concurrency.c`, race-free under ThreadSanitizer).
- **Debugging & multi-file builds:** `-g` DWARF v4 + `.dSYM` generation verified via `xcrun dwarfdump --verify` and live `lldb` breakpoints/frame variables; parallel multi-file compilation (`-j N`) with body-insensitive 128-bit interface-hash object caching (`--incremental-cache`).
- **Cross-compilation:** Verified ARM64 Mach-O object and executable emission (`LC_BUILD_VERSION` platform tags checked) for `arm64-apple-macosx`, `arm64-apple-ios17.0` (platform 2), and `arm64-apple-ios17.0-simulator` (platform 7).

### Progressive Formal Verification (`verified func` & `awl-verify`)
- Independent zero-Rust C++20 verification engine (`compiler/verification/Verifier.cpp`) with 128-bit interval arithmetic, exact truncating remainder bounds, and relational linear inequality solving.
- Checks `requires` preconditions at call sites, `ensures` postconditions (including `old(x)` on `inout` parameters), `assert` statements, loop `invariant` establishment/preservation with loop-modified variable havoc, loop `decreases` termination measures, division-by-zero, and overflow freedom across all arithmetic and compound assignments.
- Unmodeled constructs inside `verified func` are explicitly rejected (`unsupported`) rather than silently skipped.
- Standalone `awl-verify` CLI supports `--cold`, `--cache <dir>` (`CC_SHA256` full-context proof caching), `--max-steps`, and `--json` reports with explicit axiom ledgers and unverified-boundary disclosure.
- **Explicit verification boundary:** Proofs apply to Awl source/AST contracts only. LLVM IR lowering, LLVM optimization passes, ARM64 codegen, linking, and foreign C/Objective-C/Apple SDK calls are **not** formally verified.

### Apple Interoperability & Native Examples
- `libclang`-backed Apple SDK importer (`awlc --inspect-sdk <Framework>`, verified live against `MacOSX27.0.sdk`: `Metal` 431 ObjC classes / 5,107 C functions; `QuartzCore` 340 ObjC classes / 7,259 C functions).
- Automatic framework linking from `import <Framework>` with strict SDK existence checking (`F0001` rejects nonexistent frameworks).
- Static Non-Fragile ABI v2 `@objc class` emission (`__DATA,__objc_classlist`, `__DATA,__objc_imageinfo`, IMP thunks).
- Native macOS reference apps verified with zero Swift runtime linkage:
  - [`examples/hello-app/main.awl`](examples/hello-app/main.awl) — Interactive native AppKit counter app (`AwlHello.app`, ~54 KB).
  - [`examples/liquid-glass-app/main.awl`](examples/liquid-glass-app/main.awl) — Native macOS 26/27 Liquid Glass app using real AppKit `NSGlassEffectView`, `NSGlassEffectContainerView`, `NSBezelStyleGlass`, and `effectIsInteractive` (`AwlGlass.app`, ~75 KB).
  - [`examples/appkit-window/main.awl`](examples/appkit-window/main.awl) & [`examples/appkit-counter/main.awl`](examples/appkit-counter/main.awl) — Native AppKit + `@objc` + `@MainActor` probes.
  - [`examples/metal-compute/main.awl`](examples/metal-compute/main.awl) — Live `Metal.framework` GPU device + 4096-byte `MTLBuffer` allocation with formally verified alignment.
  - [`examples/core-animation/main.awl`](examples/core-animation/main.awl) — Live `QuartzCore` `CALayer` float32 ObjC dispatch.

### Modular Runtime & Standard Library
- `runtime/awl_core.c`: deterministic safety traps and I/O helpers (zero static constructors).
- `runtime/awl_object.c`: atomic ARC heap allocator (`awl_alloc_object`, `awl_retain`, `awl_release`, verified under ASan+UBSan and TSan).
- `runtime/awl_concurrency.c`: `libdispatch`-backed `AwlTaskGroup` with atomic cancellation and main-thread assertions.
- `runtime/awl_stdlib.c` + `stdlib/{Core,Text,Collections}.awl`: strict RFC 3629 UTF-8 validation/counting, growable `StringBuilder`, bounds-checked `IntList`, and open-addressing `IntDict` with automatic `deinit` cleanup.

### Developer Toolchain
| Tool | Implemented Capabilities |
|---|---|
| `awlc` | Native compilation, `-O0..-O3`, `-g` (DWARF + dSYM), `-j N`, `--incremental-cache`, `--emit-{ast,ir,llvm,assembly,object}`, `--typecheck`, `--verify-only`, `--target`, `--sdk`, `--inspect-sdk`, `--verify-sdk-imports` |
| `awl` | `version`, `doctor`, `init`, `check`, `verify`, `fmt`, `abi`, `build`, `bundle` (signed macOS `.app` bundles), `run`, `clean` |
| `awl-verify` | Standalone formal verifier with `--cold`, `--cache`, `--max-steps`, `--json` |
| `awl-fmt` | Syntax-validated, idempotent canonical formatter (`--check`, `--write`) |
| `awl-abi` | ARM64 type/export layout dumper (`--layout`, `--json`) and shell-free `posix_spawn` Mach-O linkage verifier (`--inspect`) |
| `awl-lsp` | Stdio LSP 3.17 server (`initialize`, `didOpen`, `didChange`, `publishDiagnostics`, `documentSymbol`, `hover`, `shutdown`, `exit`) |

---

## Measured Benchmarks vs. Apple Swift 6.4

All measurements were collected on identical hardware (**Apple M1, 8 GiB RAM, macOS 27.2.1, Xcode 27.0 `Apple Swift 6.4`, `awlc 0.1.0-alpha` + LLVM 23.1.7**). Raw datasets and reproducible scripts live in [`benchmarks/`](benchmarks/) and [`docs/performance/performance-matrix.md`](docs/performance/performance-matrix.md).

| Workload | Apple Swift 6.4 | Awl (`awlc` 0.1.0-alpha) | Observed Delta | Caveat |
|---|---:|---:|---:|---|
| Empty typecheck startup | 147.1 ms / 42.6 MB | **20.6 ms / 21.3 MB** | **-86.0% time, -49.9% RSS** | Awl does not load a large default stdlib |
| `01_minimal` Release (`-O` / `-O2`) | 304.9 ms, 33.9 KB, run 8.24 ms | **62.9 ms, 16.9 KB, run 7.10 ms** | **-79.4% compile, -50.3% size** | Minimal program |
| `02_arith_loop` (200k primes) Release | Compile 317.4 ms, run 13.89 ms | **Compile 74.6 ms, run 12.24 ms** | **-76.5% compile, -11.9% run** | Checked overflow enabled in both |
| `05_arc_objects` (10k-node list ×500) Debug | Compile 239.1 ms, run 99.91 ms | **Compile 60.7 ms, run 40.48 ms** | **-74.6% compile, -59.5% run** | `+0` borrow-bind on unmodified `if let`/`while let` |
| `05_arc_objects` (10k-node list ×500) Release | Compile 312.1 ms, run 56.97 ms | **Compile 64.0 ms, run 34.57 ms** | **-79.5% compile, -39.3% run** | Single workload; no general interprocedural ARC opt yet |
| `07_appkit_minimal` Release | Compile 423.1 ms, run 10.21 ms | **Compile 124.4 ms, run 7.14 ms** | **-70.6% compile, -30.1% run** | Awl uses explicit `extern` decls, not full AppKit module graph |
| 20-file incremental (`-O0`/`-Onone`, `-j 8`) | Clean 539.8 ms / leaf 225.3 ms / shared 562.0 ms | **Clean 83.8 ms / leaf 70.6 ms / shared 81.6 ms** | **-84.5% clean, -68.7% leaf, -85.5% shared** | Small 20-file project; shared edit rebuilds all TUs in both |

> **Important engineering caveat:** Swift loads a far larger standard library and full Apple SDK module graph by default. These numbers are valid for the exact small/equivalent programs in `benchmarks/`; they must not be extrapolated to large production codebases until Awl supports full SDK module importing and a complete standard library.

---

## Building, Testing, and Running

### Prerequisites (macOS Apple Silicon)
- macOS with Xcode Command Line Tools (`Apple Clang`, `ld64`, `xcrun`, `MacOSX.sdk`)
- Homebrew LLVM (`brew install llvm`, tested with `23.1.7`)
- `cmake >= 3.24`, `ninja`

### Build & Run Full Test Suite

```bash
# Configure and build (presets: macos-arm64-debug, macos-arm64-release, macos-arm64-asan, macos-arm64-tsan)
cmake --preset macos-arm64-release
cmake --build --preset release

# Run all 15 CTest suites (unit, ownership, verifier soundness, IR differential, SDK importer, ABI/AppKit, tools, regression)
ctest --preset release --output-on-failure
```

### Build and Launch a Native macOS `.app`

```bash
# Simple interactive AppKit counter app (~54 KB)
./build/release/tools/awl/awl bundle examples/hello-app/main.awl \
  --name AwlHello --id org.awl-lang.AwlHello -o build/AwlHello.app
open build/AwlHello.app

# Native macOS 26/27 Liquid Glass app (~75 KB, requires macOS 26+ for NSGlassEffectView)
./build/release/tools/awl/awl bundle examples/liquid-glass-app/main.awl \
  --target arm64-apple-macosx26.0 \
  --name AwlGlass --id org.awl-lang.AwlGlass -o build/AwlGlass.app
open build/AwlGlass.app
```

### Verification, Fuzzing, Reproducible Builds & SBOM

```bash
# Verify formal contracts with proof cache
./build/release/tools/awl-verify/awl-verify --cache /tmp/awl-vcache --json examples/liquid-glass-app/main.awl

# Verify bit-for-bit reproducible Mach-O .o output
./scripts/check-reproducible-build ./build/release/compiler/driver/awlc

# Generate CycloneDX 1.5 SBOM
./scripts/generate-sbom build/sbom.cdx.json

# Validate Conventional Commit history (scopeless)
./scripts/check-commits b643c08f9b8c1bd1d9c324833619edc9bc040837..HEAD
./scripts/audit-history
```

### Verified Test & Security Results
- **CTest:** 15/15 suites passing across `debug`, `release`, and `asan` (AddressSanitizer + UndefinedBehaviorSanitizer).
- **ThreadSanitizer:** `awl_concurrency_test` and `awl_runtime_arc_test` passing with 0 data races.
- **Coverage-guided fuzzing:** 15,000 runs under Homebrew LLVM `libFuzzer` + ASan + UBSan on `tests/fuzz/fuzz_pipeline.cpp` (10,309 edges, 30,559 features, 7,500 exec/s, 0 crashes).
- **Reproducible builds:** Deterministic Awl IR, LLVM IR, and bit-for-bit identical Mach-O `.o` SHA-256 verified in CI regression suite.

---

## Current Limitations and Missing Features

Awl is an **early alpha (`0.1.0-alpha`)**. The following features are **not yet implemented, partial, or blocked** and are tracked transparently in [`docs/development/implementation-matrix.md`](docs/development/implementation-matrix.md):

- **Core language gaps:** Closures / function values, protocols & protocol conformances / witness tables, `extension` blocks, class inheritance & virtual dispatch (`vtable`), tuples, array literal & subscript lowering (`[T]` / `a[i]`), optional chaining (`?.`), nil-coalescing (`??`), default parameter values, string interpolation, `guard`, `repeat-while`, and access-control enforcement (`public`/`internal`/`private` are parsed but not enforced in `Sema`).
- **Ownership & ARC gaps:** `weak` references have no runtime side-table/zeroing yet (`is_weak` only skips strong retain/release), no `unowned` references, no partial struct-field moves, no static retain-cycle diagnostics, and no general interprocedural escape analysis / stack promotion.
- **Concurrency gaps:** `async`/`await` currently supports non-suspending zero-heap lowering only; heap-allocated coroutine suspension frames for blocking `await`, `actor` declarations, `Sendable` checking, and native Awl syntax wrapping `AwlTaskGroup` are not yet implemented.
- **Objective-C / Apple SDK / Swift interop gaps:** `SdkImporter` inspects Apple SDK headers via `libclang`, but does not yet inject parsed ObjC classes/methods directly into Awl's `Sema` symbol table (Awl code still writes explicit `extern func` declarations for C/ObjC bridges). Static `@objc class` metadata currently supports instance methods without Objective-C ivars/properties, blocks, or `NSError**` bridging. Direct Swift binary ABI / SwiftUI interop is not implemented.
- **Formal verification gaps:** Non-linear arithmetic, heap/reference aliasing, floating-point verification, array bounds proofs, and generic verified functions are unmodeled (explicitly rejected rather than unsoundly accepted). Compiler backend and FFI calls remain outside the verified TCB.
- **Standard library & tooling gaps:** No generic `Array<T>` / `Dictionary<K, V>` / `Set<T>` language containers (only C17-backed `IntList` / `IntDict` / `StringBuilder`), no Unicode grapheme/normalization, URL/JSON/Date/Regex APIs, no package manager / dependency resolver (`awl.toml` build manifest execution), no `awl-doc` or `awl-prof`, and basic LSP (diagnostics/symbols/hover only — no completion, go-to-definition, or rename).
- **Platform & release blockers:**
  - iOS device (`arm64-apple-ios17.0`) and iOS Simulator (`arm64-apple-ios17.0-simulator`) binaries are cross-compiled and Mach-O validated, **not executed** (no ready simulator runtime or attached iOS device on the development host).
  - Intel macOS (`x86_64`) and iPadOS secondary targets are untested.
  - Developer ID signing / notarization and remote GitHub Actions CI runs are pending.

---

## Documentation & Audit Artifacts

| Path | Description |
|---|---|
| [`docs/audit/`](docs/audit/) | 21 mandatory source-level upstream audits (Swift, `swift-syntax`, `swift-evolution`, `objc4`, Rattle, LLVM/Clang), licensing, security model, ADRs, and 30-item Swift weakness matrix |
| [`specification/`](specification/) | Draft v0.1 formal language specification (lexical, syntax, types, ownership, semantics, IR, ABI, ObjC interop, verification, concurrency, stdlib) |
| [`docs/development/implementation-matrix.md`](docs/development/implementation-matrix.md) | Subsystem implementation & test status matrix |
| [`docs/development/verification-matrix.md`](docs/development/verification-matrix.md) | Proof obligations, TCB, and verification boundaries |
| [`docs/performance/performance-matrix.md`](docs/performance/performance-matrix.md) | Swift 6.4 vs Awl benchmark methodology and raw results |
| [`docs/security/security-matrix.md`](docs/security/security-matrix.md) | Security findings, fixes, and regression validation |
| [`docs/development/commit-compliance-matrix.md`](docs/development/commit-compliance-matrix.md) | Commit policy compliance & history audit |

---

## License

Licensed under the **Apache License 2.0 with LLVM Exceptions**. See [`LICENSE`](LICENSE) and [`docs/audit/licensing.md`](docs/audit/licensing.md).
