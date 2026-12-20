# Awl

**Awl** is an independently compiled native application programming language targeting Apple Silicon (`macOS`, `iOS`, and `iOS Simulator`), built to address measurable compiler, runtime, interoperability, security, and predictability weaknesses in Swift while preserving native Apple application development.

- **Status:** Active Alpha (`0.1.0-alpha`) — full end-to-end native compiler, modular ARC/concurrency/hardening runtime, formal verifier, developer tooling, signed macOS `.app` bundling, and multi-layer binary hardening. **Not yet production-ready** (see [Current Limitations and Remaining Gaps](#current-limitations-and-remaining-gaps)).
- **Source extension:** `.awl`
- **Executables:** `awlc` (compiler), `awl` (CLI + `awl.toml` build runner), `awl-verify` (formal verifier), `awl-fmt` (formatter), `awl-abi` (ABI/Mach-O inspector), `awl-lsp` (LSP 3.17 server)
- **Implementation stack:** Modern C++20 (compiler & tools, ~21.0k LOC), C17 (modular runtime, ~1.8k LOC), Objective-C++ (public-ABI `libobjc.A.dylib` bridge, ~0.5k LOC)
- **Toolchain constraints:** Zero Rust, zero Zig, zero `swiftc` transpilation, zero copied APSL `objc4` code. Dynamically linked against pinned LLVM/Clang `23.1.7` (`libLLVM`, `libclang`) and Apple platform frameworks.

---

## Design Principles

Awl combines selected engineering principles from three audited upstream ecosystems ([docs/audit/](docs/audit/)):

1. **Swift-inspired high-level ergonomics — without exponential type checking:** Local bidirectional type inference, zero global constraint backtracking, zero implicit numeric conversions, deterministic overload rules, value types, classes with inheritance & vtable dispatch, protocols & generic constraints, extensions, escaping ARC closures, tuples, first-class `[T]` arrays, universal `T?` optionals, payload enums, typed errors, and bounded generics.
2. **Objective-C public ABI interoperability — without private runtime coupling:** `libclang`-backed Apple SDK header inspection and direct C declaration synthesis (`--import-sdk-decls`), automatic framework linking from `import <Framework>`, static Non-Fragile ABI v2 `@objc class` metadata + stored ivars (`_ivar_t` / `OBJC_IVAR_$_*`), and dynamic linkage strictly to Apple's public `/usr/lib/libobjc.A.dylib` entrypoints.
3. **Rattle-inspired ownership & progressive formal verification — without Rust dependencies:** Flow-sensitive ownership checking (`borrow`, `inout`, `move`, `noncopyable`), thread-safe zeroing `weak` references, static `Sendable` capture checks, and an independent C++20 verification condition engine for `verified func` (`requires`, `ensures`, `old(x)`, `invariant`, `decreases`) with explicit trust boundaries and zero silent downgrades.
4. **Built-in crash-free binary hardening (`--harden`):** Opt-in post-`-O2` LLVM IR + link-time anti-reverse-engineering pass (string/class-name encryption, MBA + opaque predicates, SSA-safe control-flow flattening, symbol obfuscation + `strip -x` + PIE, and opt-in `sysctl`/`dlsym(ptrace)` anti-debug) that preserves `llvm::verifyModule`, ARC, Objective-C ABI metadata, and `codesign --verify --strict`.

---

## Compiler Pipeline Architecture

```text
.awl source(s)
  ├── SourceManager          (UTF-8/NUL validation, 64 MiB cap, O(log L) spans)
  ├── Lexer                  (compact 16-byte tokens, string interpolation, interned symbols)
  ├── Parser                 (Pratt + recursive descent, depth cap 256)
  ├── Ast                    (flat arena vectors)
  ├── SdkImporter (libclang) (--inspect-sdk / --import-sdk-decls direct Apple SDK synthesis)
  ├── Sema + TypeRegistry    (32-bit interned types, local bidirectional checking, protocols,
  │                           extensions, inheritance/override/final, access control,
  │                           Sendable/MainActor/async checks, bounded monomorphization)
  ├── OwnershipChecker       (definite init, use-after-move, double-move,
  │                           inout aliasing, noncopyable borrow escape)
  ├── Verifier               (128-bit interval + relational linear solver,
  │                           old(x), loop havoc, decreases, explicit axiom ledger)
  ├── AwlIR + verify_ir      (typed SSA IR, fat ARC closures, vtables, mandatory verification,
  │                           reference IR interpreter for differential testing)
  ├── Optimizer              (store-to-load forwarding, overflow-preserving const fold,
  │                           branch/block folding, final devirtualization, ARC contraction, DCE)
  ├── LlvmCodegen (LLVM 23)  (RPO block emission, checked traps, DWARF v4 -g + dSYM,
  │                           static Non-Fragile ObjC ABI v2 classes + stored ivars)
  ├── BinaryHardener (opt-in)(post--O2 string encryption, MBA, opaque predicates, SSA-safe CFF,
  │                           L3 decoys, symbol obfuscation, verified via llvm::verifyModule)
  └── Platform Linker        (Apple clang/ld64 + -Wl,-dead_strip + -Wl,-pie + strip -x + Apple SDK)
```

---

## Verified Capabilities (`0.1.0-alpha`)

Every capability listed below is implemented, built, and verified on Apple Silicon (`Apple M1`, `macOS 27.2.1`, `Xcode 27.0 beta`, `MacOSX27.0.sdk`, `Homebrew LLVM 23.1.7`):

### Core Language & Type System (`awlc`)
- **Types & data modeling:** Primitives (`Bool`, `Int8`..`Int64`, `UInt8`..`UInt64`, `Float32`, `Float64`, `String`, `RawPointer`, `ObjCObject`), `struct`, `class` (atomic ARC + `init`/`deinit`), **class inheritance with `override`, `super`, `final` (auto-devirtualized) and 4-instruction ARM64 vtable dispatch**, **tuples `(A, B)`** with `.0`/`.1` and `let (a, b) = ...` destructuring, **universal `T?` optionals** (zero-overhead niche for classes + tagged `{ i1, T }` for value types), **first-class ARC `[T]` arrays** with indexing/mutation/`.count`/`.append`/`.pop`/`for x in arr`, **`String` `+`/`==` and `"\(expr)"` string interpolation**, payload `enum` with exhaustive `switch`, and `typealias`.
- **Abstractions & modularity:** **`protocol` declarations, conformances, and generic constraints `<T: Proto>`** (`S0034`), **`extension` blocks** on structs, classes, enums, and primitive types (e.g. `extension Int64`), **`private` access control enforcement** (`S0032`), **escaping ARC closures `{ (x: Int64) -> Int64 in ... }` and first-class function values `(A) -> B`** (fat `{ fn_ptr, env_ptr }` ABI with ARC capture environments and contextual parameter inference), and bounded generic monomorphization (recursion cap 64).
- **Control flow & ergonomics:** `if`/`else`, `if let`, `while`, `while let`, `repeat { ... } while cond`, **`guard` / `guard let ... else`**, optional chaining (`?.`), nil-coalescing (`??`), ternary (`cond ? a : b`), default parameter values, overflow-free `for ... in` (`..<`, `...`, and `[T]`), `break`/`continue`, LIFO `defer` cleanup, and zero-heap typed `throws(E)` / `try` / `throw` / `do ... catch`.
- **Memory safety & ownership:** Thread-safe **zeroing `weak` references** (`runtime/awl_object.c` side-table with zero-overhead strong fast path via `kWeakBit`), checked integer overflow / div-by-zero / signed `MIN / -1` / invalid shift traps in safe mode, explicit wrapping arithmetic (`&+`, `&-`, `&*`), `unsafe { ... }` blocks for FFI and `assume` axioms, and static ownership diagnostics `O0001`–`O0006`.
- **Concurrency:** Static `@MainActor` isolation (`S0029`) + runtime assertion `awl_assert_main_actor()`, static `async`/`await` enforcement (`S0030`), **native ARC `TaskGroup` (`TaskGroup()`, `.add(...)`, `.waitAll()`, `.cancel()`, `.isCancelled`)**, **parallel off-main-thread `await taskRun(...)`** backed by Apple `libdispatch`, and **static `Sendable` capture validation (`S0036`)** — verified race-free under ThreadSanitizer.
- **Debugging, multi-file & cross-compilation:** `-g` DWARF v4 + `.dSYM` verified with `xcrun dwarfdump --verify` and live `lldb`; parallel multi-file compilation (`-j N`, 8 MiB pthread worker stacks) with body-insensitive 128-bit interface-hash caching (`--incremental-cache`); verified ARM64 Mach-O emission for `arm64-apple-macosx`, `arm64-apple-ios17.0`, and `arm64-apple-ios17.0-simulator`.

### Binary Hardening & Anti-Reverse-Engineering (`--harden`)
Full architecture, CLI reference, and honest threat model are documented in [`docs/security/binary-hardening.md`](docs/security/binary-hardening.md).

- **5-layer post-`-O2` protection (`--harden`, `--harden-level=1|2|3`, `--harden-seed=<u64>`, `--harden-anti-debug`):**
  1. **String & class-name encryption (Level ≥ 1):** Compile-time ARX/SplitMix64 keystream + per-literal 64-bit nonce + O(1) atomic-cached runtime decryption (`awl_harden_decrypt_cached`), covering both direct uses and `-O2`-folded `ConstantStruct` (`awl.String`) literals while strictly preserving Apple `__TEXT,__objc_*` / `__DATA,__objc_*` sections.
  2. **Overflow-safe MBA & opaque predicates (Level ≥ 2):** Algebraic Mixed Boolean-Arithmetic substitution on `i32`/`i64` `add`/`sub`/`xor` + volatile-seeded opaque zero `((x * (x + 1)) & 1) == 0`.
  3. **SSA-safe Control-Flow Flattening (Level ≥ 2, decoys at Level 3):** `DemotePHIToStack` / `DemoteRegToStack` + randomized 32-bit state IDs + shuffled switch dispatch + bogus opaque transitions + Level 3 unreachable MBA decoy states.
  4. **Symbol obfuscation, stripping & PIE (Level ≥ 1):** Renames internal Awl functions to `_h_<hex>` (`InternalLinkage` on single-file executables), suppresses `-g`, enforces `-Wl,-pie`, and runs `/usr/bin/strip -x` post-link.
  5. **Opt-in runtime anti-debug (`--harden-anti-debug`):** Early `__DATA,__mod_init_func` + `main()` guard (`sysctl` `KERN_PROC_PID` `P_TRACED` + macOS `dlsym`-resolved `ptrace(PT_DENY_ATTACH)` with `#if !TARGET_OS_IPHONE`), terminating under debugger attach with status `173` (`0xAD`).
- **Verified without crashing apps:** Hardened `AwlHello.app` (54 KB) and Liquid Glass `AwlGlass.app` (70 KB) built with `--harden-level 3 --harden-anti-debug -O2` pass `plutil -lint`, `codesign --verify --strict`, 0 Swift runtime linkage, 0 leaked `awl_fn_`/`awl_m_` symbols, 0 leaked Awl-compiled UI strings, live `AWL_APP_SMOKE_TEST=1`, and immediate `status = 173` exit under `lldb`.
- **Honest security boundary:** `--harden` raises static and casual dynamic RE effort substantially, but **no software-only protector provides mathematical immunity** against a determined attacker with local root, kernel patching, or hypervisor/dynamic memory dumping. Apple `libobjc` selectors/class metadata and precompiled C/ObjC++ runtime helpers remain unencrypted by design. Never store server-side secrets in client binaries.

### Progressive Formal Verification (`verified func` & `awl-verify`)
- Independent zero-Rust C++20 verification engine (`compiler/verification/Verifier.cpp`) with 128-bit interval arithmetic, exact truncating remainder bounds, and relational linear inequality solving.
- Checks `requires`, `ensures` (including `old(x)` on `inout` parameters), `assert`, loop `invariant` with modified-variable havoc, loop `decreases` termination measures, div-by-zero, and overflow freedom. Unmodeled constructs are explicitly rejected (`unsupported`) rather than silently skipped.
- Standalone `awl-verify` CLI supports `--cold`, `--cache <dir>` (`CC_SHA256` full-context proof caching), `--max-steps`, and `--json` reports with explicit axiom ledgers.
- **Explicit verification boundary:** Proofs apply to Awl source/AST contracts only. LLVM IR lowering/optimization, binary hardening passes, ARM64 codegen, linking, and foreign C/ObjC/Apple SDK calls are **not** formally verified.

### Apple Interoperability & Native Examples
- `libclang`-backed Apple SDK importer: `--inspect-sdk <Framework>` AND **direct C declaration injection (`--import-sdk-decls`)** verified live calling real Apple framework APIs (`CACurrentMediaTime()` from `QuartzCore`, `CFAbsoluteTimeGetCurrent()` from `CoreFoundation`) with zero manual `extern` boilerplate.
- Automatic framework linking from `import <Framework>` with strict SDK existence checking (`F0001`).
- Static Non-Fragile ABI v2 `@objc class` emission (`__DATA,__objc_classlist`, `__DATA,__objc_imageinfo`, IMP thunks, **plus real `_ivar_t` / `_OBJC_$_INSTANCE_VARIABLES_<Class>` / writable `OBJC_IVAR_$_Class.field` stored ivars** verified live via Objective-C `class_getInstanceVariable` & message sends).
- Native macOS reference apps verified with zero Swift runtime linkage:
  - [`examples/hello-app/main.awl`](examples/hello-app/main.awl) — Interactive native AppKit counter app (`AwlHello.app`, 54 KB hardened).
  - [`examples/liquid-glass-app/main.awl`](examples/liquid-glass-app/main.awl) — Native macOS 26/27 Liquid Glass app using real AppKit `NSGlassEffectView`, `NSGlassEffectContainerView`, `NSBezelStyleGlass`, and `effectIsInteractive` (`AwlGlass.app`, 70 KB hardened).
  - [`examples/appkit-window/main.awl`](examples/appkit-window/main.awl) & [`examples/appkit-counter/main.awl`](examples/appkit-counter/main.awl) — Native AppKit + `@objc` + `@MainActor` probes.
  - [`examples/metal-compute/main.awl`](examples/metal-compute/main.awl) — Live `Metal.framework` GPU device + 4096-byte `MTLBuffer` allocation with formally verified alignment.
  - [`examples/core-animation/main.awl`](examples/core-animation/main.awl) — Live `QuartzCore` `CALayer` float32 ObjC dispatch.

### Modular Runtime & Standard Library
- `runtime/awl_core.c`: deterministic safety traps and I/O helpers (zero static constructors).
- `runtime/awl_object.c`: atomic ARC heap allocator + zeroing `weak` side-table (`kWeakBit` zero-overhead strong fast path, ASan+UBSan+TSan clean).
- `runtime/awl_concurrency.c`: `libdispatch`-backed `AwlTaskGroup`, off-main-thread `taskRun`, atomic cancellation, and main-thread assertions.
- `runtime/awl_harden.c`: atomic-cached ARX/SplitMix64 string decryptor, volatile opaque seed, and opt-in `sysctl`/`dlsym(ptrace)` anti-debug guard.
- `runtime/awl_stdlib.c` + `stdlib/{Core,Text,Collections}.awl`: first-class ARC `AwlVec` (`[T]`), `AwlString` (`String`), strict RFC 3629 UTF-8 validation/counting, growable `StringBuilder`, bounds-checked `IntList`, and open-addressing `IntDict`.

### Developer Toolchain
| Tool | Implemented Capabilities |
|---|---|
| `awlc` | Native compilation, `-O0..-O3`, `-g` (DWARF + dSYM), `-j N`, `--incremental-cache`, `--emit-{ast,ir,llvm,assembly,object}`, `--typecheck`, `--verify-only`, `--target`, `--sdk`, `--inspect-sdk`, `--import-sdk-decls`, `--verify-sdk-imports`, `--harden`, `--harden-level=0..3`, `--harden-seed`, `--harden-anti-debug` |
| `awl` | `version`, `doctor`, `init`, `check`, `verify`, `fmt`, `abi`, `build`, `bundle` (signed & hardened macOS `.app` bundles), `run`, `clean`, plus `awl.toml` multi-file / framework / hardening manifest builds |
| `awl-verify` | Standalone formal verifier with `--cold`, `--cache`, `--max-steps`, `--json` |
| `awl-fmt` | Syntax-validated, idempotent canonical formatter with indentation and intra-line spacing normalization (`--check`, `--write`) |
| `awl-abi` | ARM64 type/export layout dumper (`--layout`, `--json`) and shell-free `posix_spawn` Mach-O linkage verifier (`--inspect`) |
| `awl-lsp` | Stdio LSP 3.17 server (`initialize`, `didOpen`, `didChange`, `publishDiagnostics`, `documentSymbol`, `hover`, `definition`, `completion`, `shutdown`, `exit`) |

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
| `07_appkit_minimal` Release | Compile 423.1 ms, run 10.21 ms | **Compile 124.4 ms, run 7.14 ms** | **-70.6% compile, -30.1% run** | Awl uses minimal declarations, not full AppKit module graph |
| 20-file incremental (`-O0`/`-Onone`, `-j 8`) | Clean 539.8 ms / leaf 225.3 ms / shared 562.0 ms | **Clean 83.8 ms / leaf 70.6 ms / shared 81.6 ms** | **-84.5% clean, -68.7% leaf, -85.5% shared** | Small 20-file project; shared edit rebuilds all TUs in both |

> **Important engineering caveat:** Swift loads a far larger standard library and full Apple SDK module graph by default. These numbers are valid for the exact small/equivalent programs in `benchmarks/`; they must not be extrapolated to large production codebases until Awl supports full ObjC/Apple SDK module importing and a complete standard library.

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

# Run all 16 CTest suites (unit, ownership, verifier soundness, IR differential, SDK importer, ABI/AppKit, tools, regression, binary hardening)
ctest --preset release --output-on-failure
```

### Build and Launch Hardened Native macOS `.app` Bundles

```bash
# Hardened interactive AppKit counter app (54 KB executable, L3 hardening + anti-debug)
./build/release/tools/awl/awl bundle examples/hello-app/main.awl \
  --name AwlHello --id org.awl-lang.AwlHello \
  --harden-level 3 --harden-anti-debug -O2 -o build/AwlHello.app
open build/AwlHello.app

# Hardened macOS 26/27 Liquid Glass app (70 KB executable, requires macOS 26+ for NSGlassEffectView)
./build/release/tools/awl/awl bundle examples/liquid-glass-app/main.awl \
  --target arm64-apple-macosx26.0 \
  --name AwlGlass --id org.awl-lang.AwlGlass \
  --harden-level 3 --harden-anti-debug -O2 -o build/AwlGlass.app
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
- **CTest (64/64 runs):** **16/16 suites passing across all 4 presets** — `debug` (33.8 s), `release` (32.7 s), `asan` (AddressSanitizer + UndefinedBehaviorSanitizer, 44.7 s), and `tsan` (ThreadSanitizer, 87.6 s, 0 data races).
- **Coverage-guided fuzzing:** Fresh 10,000-run sweep under Homebrew LLVM 23.1.7 `libFuzzer` + ASan + UBSan (`-fno-sanitize-recover=all`) seeded with all 20 `.awl` E2E/example files including closures, inheritance, protocols, extensions, tuples, string interpolation, `TaskGroup`, `weak`, `guard`, and `harden_e2e` (**7,899 edges, 24,881 features, 5,000 exec/s, 0 crashes, 0 UB, 0 leaks**).
- **Reproducible builds:** Deterministic Awl IR, LLVM IR, and bit-for-bit identical Mach-O `.o` SHA-256 verified (`./scripts/check-reproducible-build`), plus deterministic `--harden-seed` reproducibility verified in `awl_binary_hardening_integration`.
- **Hardened `.app` verification:** `AwlHello.app` (54 KB) and `AwlGlass.app` (70 KB) built with `--harden-level 3 --harden-anti-debug -O2` pass `plutil -lint`, `codesign --verify --strict`, 0 Swift runtime linkage, 0 leaked `awl_fn_`/`awl_m_` symbols, 0 leaked Awl-compiled UI strings, live `AWL_APP_SMOKE_TEST=1`, and immediate `status = 173` exit under `lldb`.

---

## Current Limitations and Remaining Gaps

Awl is an **active alpha (`0.1.0-alpha`)**. Major language foundations (weak references, optionals, `[T]` arrays, string interpolation, tuples, extensions, protocols, closures, inheritance/vtables, `@objc` stored ivars, `--import-sdk-decls`, `TaskGroup`/`taskRun`/`Sendable`, 5-layer binary hardening, `awl.toml` manifests, LSP completion/definition) are implemented and tested, while the following areas remain **incomplete, partial, or blocked** and are tracked honestly in [`docs/development/implementation-matrix.md`](docs/development/implementation-matrix.md):

- **Advanced type system:** Protocol associated types, dynamic existential containers (`any Proto`), keypaths, macros / property wrappers, and multi-parameter variadics.
- **Ownership & ARC optimizations:** `unowned` references, partial struct-field moves, static retain-cycle diagnostics, and interprocedural escape analysis / stack promotion.
- **Concurrency:** General heap-allocated coroutine suspension frames for arbitrary blocking `await` chains and user-defined `actor` declarations (parallel `await taskRun(...)` + `TaskGroup` + `@MainActor` + `Sendable` work today).
- **Apple SDK & Swift interop:** `--import-sdk-decls` synthesizes canonical C function declarations directly from Apple SDK headers, while direct Objective-C method dot-call sugar on imported SDK classes, Objective-C blocks, `NSError**` automatic `throws` bridging, and Swift binary ABI / SwiftUI interop are not yet implemented.
- **Formal verification:** Non-linear arithmetic, heap/reference aliasing, floating-point verification, array bounds proofs, and generic verified functions remain unmodeled (explicitly rejected rather than unsoundly accepted). LLVM, binary hardening, and FFI calls remain outside the verified TCB.
- **Standard library & ecosystem:** Generic `Dictionary<K, V>` / `Set<T>` surface syntax (currently `IntDict` + `[T]` arrays), Unicode grapheme segmentation/normalization, Foundation-free URL/JSON/Date/Regex APIs, remote package dependency resolution, `awl-doc`, and `awl-prof`.
- **Platform & release blockers:**
  - iOS device (`arm64-apple-ios17.0`) and iOS Simulator (`arm64-apple-ios17.0-simulator`) binaries are cross-compiled and Mach-O validated, **not executed** (no ready simulator runtime or attached iOS device on the development host).
  - Intel macOS (`x86_64`) and iPadOS secondary targets are untested.
  - Developer ID signing / Apple notarization and remote GitHub Actions macOS CI verification are pending.

---

## Documentation & Audit Artifacts

| Path | Description |
|---|---|
| [`docs/audit/`](docs/audit/) | 21 mandatory source-level upstream audits (Swift, `swift-syntax`, `swift-evolution`, `objc4`, Rattle, LLVM/Clang), licensing, security model, ADRs, and 30-item Swift weakness matrix |
| [`docs/security/binary-hardening.md`](docs/security/binary-hardening.md) | 5-layer `--harden` architecture, CLI usage, measured results, and honest threat-model boundaries |
| [`docs/security/security-matrix.md`](docs/security/security-matrix.md) | Security findings, fixes, and regression validation |
| [`specification/`](specification/) | Draft v0.1 formal language specification (lexical, syntax, types, ownership, semantics, IR, ABI, ObjC interop, verification, concurrency, stdlib) |
| [`docs/development/implementation-matrix.md`](docs/development/implementation-matrix.md) | Subsystem implementation & test status matrix |
| [`docs/development/verification-matrix.md`](docs/development/verification-matrix.md) | Proof obligations, TCB, and verification boundaries |
| [`docs/performance/performance-matrix.md`](docs/performance/performance-matrix.md) | Swift 6.4 vs Awl benchmark methodology and raw results |
| [`docs/development/commit-compliance-matrix.md`](docs/development/commit-compliance-matrix.md) | Commit policy compliance & history audit |

---

## License

Licensed under the **Apache License 2.0 with LLVM Exceptions**. See [`LICENSE`](LICENSE) and [`docs/audit/licensing.md`](docs/audit/licensing.md).
