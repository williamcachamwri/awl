# 08. Objective-C Interoperability Specification

Grounded in audited `objc4` (`fb265098`) and Clang `CGObjCMac.cpp` / `CGObjC.cpp`
(`0cd4f3c7`).

## 8.1 Core Rules

1. Use Apple's system `/usr/lib/libobjc.A.dylib` exclusively; never ship a
   second Objective-C runtime or vendor APSL 2.0 `objc4` source code.
2. Call public ABI/runtime symbols only; never access private `isa_t`,
   `SideTable`, `cache_t`, `class_rw_t`, or `_objc_realizeClassFromSwift`.
3. Import Apple SDK declarations through Clang (`libclang` / `clang::ASTContext`)
   rather than hand-parsing SDK headers or inventing private APIs.

## 8.2 Messaging (`objc_msgSend` / `objc_msgSendSuper2`)

- On ARM64, all message sends cast `objc_msgSend` (or `objc_msgSendSuper2`
  with stack `struct objc_super2 { id receiver; Class current_class; }`) to the
  exact callee C signature `(self, _cmd, args...) -> ret`.
- **Mandatory nil-receiver guard**: Whenever receiver is nullable AND either
  the return uses `sret` (`x8`) or any argument is `ns_consumed`, `awlc` MUST
  branch on `receiver == nil` to zero-initialize `sret` and release `ns_consumed`
  arguments before skipping `objc_msgSend`.
- Selectors are emitted into `__DATA,__objc_selrefs` (`literal_pointers,no_dead_strip`)
  or registered via `sel_registerName` for dynamic lookups.

## 8.3 ARC Interoperability and Blocks

- Retained/released ObjC objects emit `@llvm.objc.*` intrinsics and run LLVM's
  `ObjCARCExpandPass` -> `ObjCARCOptPass` -> `ObjCARCContractPass` at `-O1+`.
- `+0` autoreleased return values use `"clang.arc.attachedcall"` at `-O1+`
  (upgraded to markerless `objc_claimAutoreleasedReturnValue` on macOS 13+/iOS 16+)
  and explicit inline-asm `mov fp, fp` + `objc_retainAutoreleasedReturnValue`
  at `-O0`.
- Retaining or storing Objective-C blocks MUST call `objc_retainBlock`
  (`_Block_copy`), never `objc_storeStrong` / `objc_retain` directly.
- Objective-C `NSError **` out-parameters pass a `nil`-initialized local slot
  under `__autoreleasing` semantics and retain if the error escapes the
  enclosing autorelease pool.

## 8.4 Exporting `@objc` Awl Classes

- Static `@objc` classes emit Non-Fragile ABI v2 Mach-O metadata
  (`_class_t`, `_class_ro_t`, `_method_list_t`, `_ivar_list_t`,
  `__DATA,__objc_classlist`, `__DATA,__objc_imageinfo`) so `dyld` and `libobjc`
  (`checkIsKnownClass`) register them identically to Clang-compiled classes.
- Dynamic/runtime-registered classes use `objc_allocateClassPair` +
  `class_addIvar` + `class_addMethod` + `class_addProtocol` +
  `objc_registerClassPair`.
