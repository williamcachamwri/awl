# Objective-C Language Lowering Audit (Clang)

- Repository: `https://github.com/llvm/llvm-project`
- Pinned commit: `0cd4f3c715ff6b9b2c99662a260d93347678c216`
- Inspected files: `clang/lib/CodeGen/CGObjCMac.cpp`, `clang/lib/CodeGen/CGObjC.cpp`, `clang/lib/Sema/SemaObjC.cpp`, `clang/lib/Basic/Targets/AArch64.cpp`.

## 1. Message Dispatch and Specialized Entrypoints

- On ARM64, `objc_msgSend_stret` and `_fpret` do not exist (`runtime/message.h:137-190`); `objc_msgSend` and `objc_msgSendSuper2` are cast directly to the callee's exact C/ObjC signature (`CGObjCMac.cpp:2780-2827`), because AAPCS64 places `sret` in `x8` without shifting `x0` (`self`) or `x1` (`_cmd`).
- **Critical nil-receiver rule** (`CGObjCMac.cpp:1860-1968, 2792-2857`): `objc_msgSend(nil, ...)` zeroes `x0, x1, d0..d3` (`objc-msg-arm64.s:610-617`), NOT `sret` memory and NOT `ns_consumed` arguments. Callers MUST emit a nil guard to zero `sret` and release `ns_consumed` params when receiver can be `nil`.
- Specialized allocation/dispatch lowering (`CGObjC.cpp:395-454, 542-589`): `[Cls alloc]` -> `objc_alloc`, `[[Cls alloc] init]` -> `objc_alloc_init`, `retain`/`release`/`autorelease` -> direct runtime calls.

## 2. Direct Methods, Blocks, and ARC Return-Value Handoff

- **`objc_direct`** (`SemaObjC.cpp:1609-1629`, `CGObjCMac.cpp:4586-4970`): Forbidden on protocols, omitted from `_method_list_t`, called directly as `(self, args...) -> ret` without `_cmd`, using precondition checks/thunks for class realization (`[self self]`) and nullable receivers.
- **Blocks** (`CGObjC.cpp:2349-2392, 2566-2644`, `NSObject.mm:249-251`): Retaining a block MUST call `objc_retainBlock` (`_Block_copy`) rather than `objc_retain`/`objc_storeStrong` so stack blocks promote to the heap on escape.
- **ARC RV optimization** (`CGObjC.cpp:2394-2498`, `ObjCARCContract.cpp:439-563`, `AArch64ISelLowering.cpp:11268-11288`):
  - At `-O1+` on ARM64: attach `"clang.arc.attachedcall"` operand bundle (`objc_retainAutoreleasedReturnValue`), upgraded by `ObjCARCContractPass` on macOS 13+/iOS 16+ to markerless `objc_claimAutoreleasedReturnValue` (eliminating `mov fp, fp` / `0xaa1d03fd`).
  - At `-O0`: emit explicit inline-asm marker + call, because GlobalISel does not support `"clang.arc.attachedcall"`.

## 3. Nullability, Availability, Ownership, and `NSError **`

- **Ownership & bridging attributes** (`SemaObjC.cpp:1472-2136`): `NSReturnsRetained`, `NSReturnsNotRetained`, `NSReturnsAutoreleased`, `CFReturnsRetained`, `CFReturnsNotRetained`, `NSConsumed`, `CFConsumed`, `NSConsumesSelf`, `ObjCBridgeAttr`.
- **`NSError **` writeback** (`SemaObjC.cpp:1314-1371, 2018-2049`): Out-parameters default to `NSError * __autoreleasing *`; Awl callers initialize the slot to `nil` and retain if escaping the enclosing autorelease pool; exported Awl throwing methods check `outError != NULL` and store an autoreleased `NSError *`.
- **Availability** (`CGObjC.cpp:4017-4147`): Lowers to `__isPlatformVersionAtLeast(MachOPlatformID, Major, Minor, Subminor)` (no Foundation dependency required on macOS 10.15+/iOS 13+).
- **ARM64 `BOOL`**: `DarwinAArch64TargetInfo::UseSignedCharForObjCBool = false` (`AArch64.cpp:1974`) -> 1-byte `_Bool` (`0`/`1`, encoding `'B'`), never `signed char`.
