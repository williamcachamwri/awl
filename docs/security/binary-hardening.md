# Awl Binary Hardening & Anti-Reverse-Engineering (`--harden`)

## Purpose

Awl provides a built-in, opt-in LLVM IR + link-time binary hardening pipeline (`--harden`, `--harden-level=0..3`, `--harden-seed=<u64>`, `--harden-anti-debug`) designed to substantially raise the effort required for static and casual dynamic reverse engineering of shipped native macOS/iOS Mach-O binaries **without breaking**:

- ARM64 ABI compliance and `llvm::verifyModule` soundness
- Automatic Reference Counting (ARC), closures, generics, and `throws(E)` cleanup
- Apple Objective-C Non-Fragile ABI v2 metadata (`@objc class`, ivars, IMP thunks)
- Native AppKit / UIKit / Metal / QuartzCore / Liquid Glass runtime behavior
- `codesign --verify --strict` and macOS Gatekeeper / sandbox compatibility

## Architecture & Pipeline Placement

Implementation lives in:
- `compiler/codegen/BinaryHardener.h` / `compiler/codegen/BinaryHardener.cpp`
- `compiler/codegen/LlvmCodegen.cpp` (invoked **after** LLVM's `-O2`/`-O3` optimization pipeline, followed immediately by `llvm::verifyModule`)
- `compiler/driver/main.cpp` (CLI flags, `-g` suppression, `-Wl,-pie`, post-link `/usr/bin/strip -x`)
- `runtime/awl_harden.h` / `runtime/awl_harden.c` (runtime decryption cache, volatile opaque seed, opt-in anti-debug guard)
- `tools/awl/main.cpp` (`awl.toml` keys `harden`, `harden_level`, `anti_debug`, and `awl bundle` forwarding)

Running the hardening pass **after** LLVM `-O2` ensures two properties simultaneously:
1. Business logic retains `-O2` performance before obfuscation is layered on.
2. LLVM's `InstCombine`, `SCCP`, and `SimplifyCFG` cannot silently fold away the MBA expressions, opaque predicates, encrypted string calls, or control-flow flattening dispatcher.

Every transformed `llvm::Module` is immediately validated with `llvm::verifyModule` before ARM64 object emission; malformed IR fails the build cleanly instead of producing a crashing binary.

## Five Hardening Layers

| Layer | Enabled At | Mechanism | Stability & ABI Safety |
|---|---|---|---|
| **1. String & Class-Name Encryption** | Level ≥ 1 | Compile-time ARX/SplitMix64 keystream encryption with per-literal 64-bit nonce and O(1) atomic-cached runtime decoding (`awl_harden_decrypt_cached`). Rewrites both direct instruction uses and `-O2`-folded `ConstantStruct` (`awl.String`) aggregates, plus `awl.cname.*` runtime class names. | Strictly skips all `__TEXT,__objc_*` and `__DATA,__objc_*` sections so `libobjc.A.dylib` dispatch never breaks. |
| **2. Overflow-Safe MBA & Opaque Predicates** | Level ≥ 2 | Substitutes `i32`/`i64` `add`, `sub`, and `xor` instructions with algebraically equivalent Mixed Boolean-Arithmetic identities (clearing `nsw`/`nuw` poison flags) and injects volatile-seeded opaque zero predicates `((x * (x + 1)) & 1) == 0` via `awl_harden_opaque_seed()`. | Exact bit-for-bit 2's-complement equivalence; never alters checked-overflow trap semantics. |
| **3. SSA-Safe Control-Flow Flattening (CFF)** | Level ≥ 2 (+ Level 3 decoys) | Demotes cross-block SSA values and PHI nodes safely via `llvm::DemotePHIToStack` / `llvm::DemoteRegToStack`, assigns randomized 32-bit state IDs, shuffles `switch` cases, and inserts opaque bogus transitions. Level 3 injects unreachable MBA decoy states. | Preserves exact control flow, loops, `defer`, ARC cleanup, and `throws` paths without corrupting SSA. |
| **4. Symbol Obfuscation, Strip & PIE** | Level ≥ 1 | Renames internal Awl functions (`awl_fn_*`, `awl_m_*`) to `_h_<hex>` with `InternalLinkage` on single-file executables, suppresses `-g` DWARF emission, enforces `-Wl,-pie`, and executes `/usr/bin/strip -x` post-link. | Preserves `_main`, `extern` C entrypoints, and `@objc` IMP thunks required by the dynamic linker and Apple runtime. |
| **5. Runtime Anti-Debug Guard** | `--harden-anti-debug` | Registers `awl_harden_init_guard()` in `__DATA,__mod_init_func` and at `main()` entry. Checks `sysctl(CTL_KERN, KERN_PROC, KERN_PROC_PID)` `P_TRACED` and on macOS resolves `ptrace(PT_DENY_ATTACH)` via `dlsym(RTLD_DEFAULT, ...)` (avoiding a static `_ptrace` import stub). Exits with status `173` (`0xAD`) under debugger attachment. | `#if !TARGET_OS_IPHONE` guards `ptrace` so iOS builds remain free of private/disallowed macOS-only syscalls. Opt-in so developers can still debug normal builds. |

## CLI & Manifest Usage

```bash
# Direct compiler usage
awlc -O2 --harden app.awl -o app                                    # default level 2
awlc -O2 --harden-level 3 --harden-anti-debug app.awl -o app        # maximum hardening + anti-debug
awlc -O2 --harden-level 3 --harden-seed 12345 app.awl -o app        # deterministic seed for reproducible CI

# Signed hardened macOS .app bundle
awl bundle examples/liquid-glass-app/main.awl \
  --target arm64-apple-macosx26.0 \
  --name AwlGlass --id org.awl-lang.AwlGlass \
  --harden-level 3 --harden-anti-debug -O2 -o build/AwlGlass.app
```

In `awl.toml`:
```toml
[package]
name = "myapp"
sources = ["src/helper.awl", "src/main.awl"]
opt_level = 2
harden = true
harden_level = 3
anti_debug = true
```

## Measured Verification Evidence

Verified live on Apple M1 (`macOS 27.2.1`, `LLVM 23.1.7`, `Xcode 27.0`) via CTest #16 (`awl_binary_hardening_integration` -> `scripts/run-harden-tests`, `tests/abi/harden_e2e.awl`) and hardened native `.app` bundles:

- **End-to-end hardened suite (`harden_e2e.awl`):** Passes across `debug`, `release`, `asan`, and `tsan` presets at levels 1, 2, 3, and `--harden-anti-debug`:
  - Exact semantic parity (`chk=2964 len=52`) across unhardened `-O2` and hardened levels 1–3.
  - Zero plaintext sensitive strings or internal function names in `strings` / `nm` output.
  - Determinism verified: identical `--harden-seed` produces identical hardened Mach-O `.o` SHA-256; different seeds produce distinct `.o` hashes.
  - Under `lldb`: `--harden-anti-debug` binary terminates immediately with `status = 173 (0x000000ad)`.
- **Hardened native AppKit & Liquid Glass `.app` bundles (`--harden-level 3 --harden-anti-debug -O2`):**
  - `build/AwlHello.app` (54 KB executable) and `build/AwlGlass.app` (70 KB executable): `plutil -lint` OK, `codesign --verify --strict` valid on disk, 0 Swift runtime linkage, 0 leaked `awl_fn_`/`awl_m_` symbols, 0 leaked Awl-compiled UI strings, live `AWL_APP_SMOKE_TEST=1` PASS, and immediate `status = 173` exit under `lldb`.

## Honest Threat Model & Limitations

Awl adheres strictly to engineering honesty — **no software-only binary protector provides mathematical immunity against reverse engineering**:

1. **What `--harden` meaningfully resists:** Automated `strings` scraping, symbol-table inspection (`nm`/`otool`), casual static decompilation in Hopper/IDA/Ghidra (broken by CFF + MBA + opaque predicates + encrypted literals), and casual `lldb` attachment (`--harden-anti-debug`).
2. **Required unencrypted metadata:** Apple's `libobjc.A.dylib` requires selector strings (`__TEXT,__objc_methname`) and exported `@objc` class/ivar metadata to remain readable for runtime dispatch.
3. **Precompiled runtime archive scope:** `--harden` transforms Awl-compiled LLVM IR modules. Precompiled C/Objective-C++ helper libraries (`libawl_runtime.a`, `libawl_objc_runtime.a`) are not passed through `BinaryHardener`.
4. **Determined local attackers:** An analyst with local root privileges, a custom/patched kernel, hardware breakpoints, hypervisor tracing, or dynamic instrumentation (e.g., Frida/DTrace after defeating user-space `sysctl`/`ptrace`) can still dump decrypted strings at runtime or analyze flattened basic blocks over time.
5. **Security guidance:** Never embed master signing keys, private server credentials, or trust-critical authorization secrets in any client application binary — harden client IP/logic with `--harden`, and keep true secrets on authenticated servers.
