# LLVM and Clang Infrastructure Audit

- Repository: `https://github.com/llvm/llvm-project`
- Pinned commit: `0cd4f3c715ff6b9b2c99662a260d93347678c216`
- Local pinned binary toolchain: Homebrew LLVM `23.1.7` (`/opt/homebrew/opt/llvm`)
- License: `Apache-2.0 WITH LLVM-exception` (`LICENSE.TXT:1-222`; note embedded object-form exception at L210-213 and legacy UIUC notices at L236-278).

## 1. ARM64 Darwin Target and ABI

Source evidence: `clang/lib/Basic/Targets/AArch64.cpp` (L134-290, L1524-1547, L1798-1801, L1966-2027), `llvm/lib/Target/AArch64/AArch64ISelLowering.cpp` (L342-373, L9394-9972, L10208-11558, L11753-12282, L13865-14180, L34673-35068).

Key Darwin PCS differences from generic AAPCS64:
- **Variadics**: All variadic args pass on the stack (`CC_AArch64_DarwinPCS_VarArg`); `va_list` is 64-bit `char *` (`CharPtrBuiltinVaList`), not 256-bit AAPCS struct.
- **Small scalars**: Non-vararg `i1`/`i8`/`i16` stack arguments pack at natural alignment instead of 8-byte slots; `BOOL` is `zeroext i1`.
- **Types**: `int64_t` is `long long`, `long double` is 64-bit IEEE double, `wchar_t` is signed 32-bit, `x18` is reserved by the OS.
- **Aggregates**: HFA/HVAs (e.g., `CGRect`, `CGPoint`) require homogeneous LLVM `[N x float/double]` array types to occupy contiguous `v0..v7` registers (`functionArgumentNeedsConsecutiveRegisters`). Large non-HFA returns pass `sret` in `x8` and do NOT return the `sret` pointer in `x0`.
- **DataLayout**: Always obtain dynamically via `TargetMachine::createDataLayout()` rather than hardcoding.
- **`swifterror` & `ptrauth`**: `CallingConv::Swift` routes through `CC_AArch64_DarwinPCS`; `arm64e` composes `"ptrauth"` call bundles with ObjC `"clang.arc.attachedcall"` (`AUTH_CALL_RVMARKER`).

## 2. Mach-O Object Generation

Source evidence: `llvm/lib/MC/MachObjectWriter.cpp` (L68-1162).

- Emitting `.o` via LLVM `TargetMachine` gives Awl `MH_SUBSECTIONS_VIA_SYMBOLS`, `arm64e` ptrauth subtype promotion, `LC_BUILD_VERSION` (deployment target + SDK version), `LC_LINKER_OPTION` (`!llvm.linker.options` auto-linking), `LC_LINKER_OPTIMIZATION_HINT`, and zero-addressed `__DWARF` sections automatically.
- Enforces Mach-O's 255-section limit (`L598-602`).

## 3. LLVM IR Verifier Soundness Boundary

Source evidence: `llvm/lib/IR/Verifier.cpp` (L12-13, L249-279, L3197-3220, L3858-4620, L5091-5765, L6210-6314, L7645-8203).

- `Verifier.cpp` checks CFG terminators, SSA dominance, PHI alignment, operand typing, `swifterror`/`ptrauth`/`clang.arc.attachedcall` syntax, and debug-info structure.
- **What it does NOT verify**: pointer/pointee memory safety under opaque `ptr`, bounds, use-after-free, UB (`poison`/`undef`/`nsw`), truthfulness of `noalias`/`nonnull`/`readonly`, ARC retain/release balance, or C/ObjC ABI match (direct call signature mismatch passes on non-intrinsics, `L4332-4334`).
- **API footgun**: `llvm::verifyModule` and `llvm::verifyFunction` return `true` on ERROR (`L8177-8203`).

## 4. Reusable ObjC ARC LLVM Passes

Source evidence: `llvm/lib/Transforms/ObjCARC/{CMakeLists.txt,ObjCARCExpand.cpp,ObjCARCOpts.cpp,ObjCARCContract.cpp,ObjCARC.cpp,ARCRuntimeEntryPoints.h}`.

- Only 3 transform passes exist in this revision: `ObjCARCExpandPass`, `ObjCARCOptPass` (which now includes `OptimizeAutoreleasePools`; standalone `ObjCARCAPElim` no longer exists), and `ObjCARCContractPass`.
- Reusing `@llvm.objc.*` intrinsics + `"clang.arc.attachedcall"` (`-O1+`) + `"objc_arc_inert"` + `!clang.imprecise_release` lets Awl inherit LLVM's proven ObjC ARC contraction and markerless `objc_claimAutoreleasedReturnValue` lowering for macOS 13+/iOS 16+.

## 5. Clang AST vs Hand-Parsing Apple SDK Headers

Source evidence: `clang/lib/AST/ASTContext.cpp` (L1022-1208, L1747-2929, L5892-6780, L8608-11987, L14473-14476).

- Apple SDK headers rely on target macros, Clang Modules (`ExternalASTSource`), Darwin bitfield/packed/aligned record layout, lightweight ObjC generics, categories, nullability, and ARC ownership attributes.
- Awl MUST reuse Clang (`libclang` for initial SDK header inspection, expanding to embedded `clang::ASTContext` / Clang Modules where full record layout & ObjC generic metadata are required) rather than hand-parsing Apple SDK headers.
