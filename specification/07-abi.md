# 07. Native ARM64 Darwin ABI Specification

Grounded in audited `llvm-project` (`0cd4f3c7`) and `objc4` (`fb265098`).

## 7.1 Target Triples and DataLayout

- Primary targets: `arm64-apple-macosx<ver>`, `arm64-apple-ios<ver>`,
  `arm64-apple-ios<ver>-simulator` (and `arm64e-*` with pointer authentication).
- DataLayout MUST be queried from LLVM `TargetMachine::createDataLayout()` for
  the exact triple rather than hardcoded.
- Platform register `x18` is reserved and never allocated.

## 7.2 Calling Conventions and Scalar Representation

- External C / Objective-C symbols follow Darwin AAPCS64 (`CC_AArch64_DarwinPCS`):
  - Fixed integer/pointer arguments in `x0..x7`; floating-point/SIMD arguments
    in `v0..v7`; overflow on stack with natural alignment packing for `i1`/`i8`/`i16`.
  - All variadic arguments pass strictly on the stack (`CC_AArch64_DarwinPCS_VarArg`);
    `va_list` is 64-bit `char *`.
  - `Bool` / ObjC `BOOL` is 1-byte `zeroext i1` (`0` or `1`, ObjC encoding `'B'`).
  - `Int` / `UInt` are 64-bit (`Int64` / `UInt64` on ARM64).
  - C `long double` on Darwin ARM64 is 64-bit `Float64`.
- Struct layout: C-compatible natural field alignment (`@repr(C)` / imported C
  structs) matches Clang's `ASTRecordLayout`.
- Homogeneous Floating-point Aggregates (HFAs, up to 4 `Float32`/`Float64`
  fields such as `CGPoint`, `CGSize`, `CGRect`) lower to homogeneous LLVM
  arrays `[N x float/double]` to pass/return in `v0..v3`.
- Large non-HFA returns pass an indirect `sret` pointer in `x8`; callers never
  assume `x0` returns the `sret` pointer on Darwin.

## 7.3 Symbol Mangling (v0.1, Pre-Stable ABI)

Awl v0.1 ABI is explicitly **unstable** until v1.0.

- `extern "C"` / `@export("name")` functions emit unmangled C linkage names
  (Mach-O adds leading `_` automatically).
- Internal Awl module symbols use deterministic prefix mangling:
  `awl_<module>_<type>_<func>` (with length-prefixed disambiguation when
  overloads or generics are present).
- Application entry point `func main()` emits C-compatible `int main(int argc,
  char **argv)` wrapper returning `0` (or explicit `Int32` exit code).

## 7.4 Error Calling Convention

- Typed `throws(E)` functions pass a hidden error out-slot (or LLVM `swifterror`
  register `x21` once validated by ABI differential tests) so common typed
  error paths avoid mandatory heap allocation.
- Exported `@objc` throwing methods lower to Objective-C `NSError * __autoreleasing *`
  out-parameters returning `BOOL` / nullable pointer.
