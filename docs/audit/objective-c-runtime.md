# Objective-C Runtime Audit (`objc4`)

- Repository: `https://github.com/apple-oss-distributions/objc4`
- Pinned commit: `fb265098298302243cd7eeaa1f63f0ba7786dd9a`
- License: APSL 2.0 (`APPLE_LICENSE`, L1-367) - **do NOT vendor or copy `objc4` source into Awl**; link dynamically against `/usr/lib/libobjc.A.dylib`.

## 1. Object Representation, ISA, and Tagged Pointers

Source evidence:
- `runtime/objc-private.h` (L97-130), `runtime/objc-object.h` (L44-118, L161-588)
- `runtime/Messengers.subproj/objc-msg-arm64.s` (L543-608)
- `runtime/objc-runtime-new.mm` (L4118-4145, L9654-9741)

Key findings:
- Non-pointer `isa_t` packs shifted class pointer, `extra_rc`, `has_sidetable_rc`, `weakly_referenced`, and `has_cxx_dtor` into the 64-bit `isa` word on instances, while class objects keep raw pointer ISAs (`initClassIsa`, `objc-object.h:305-312`). Bitfield layout is architecture- and OS-private (`runtime/isa.h`).
- On ARM64, tagged pointers set MSB bit 63 (`cmp p0, #0; b.le LNilOrTagged`), encode basic tags in bits `0..2` and extended 8-bit tags for tag `7`, and randomize pointer bits at startup via `initializeTaggedPointerObfuscator()` (`arc4random_buf`, `objc-runtime-new.mm:9654-9682`).
- ARC and weak operations short-circuit tagged pointers and `nil` (`_objc_isTaggedPointerOrNil`, `NSObject.mm:1971-2015`, `objc-weak.mm:398`).

## 2. Reference Counting, Weak Table, and Autorelease Pools

Source evidence:
- `runtime/objc-object.h` (L592-948), `runtime/NSObject.mm` (L107-208, L362-716, L719-1536, L1628-1965)
- `runtime/objc-weak.mm` (L32-508), `runtime/objc-sync.mm` (L34-493)

Key findings:
- Inline refcounts increment/decrement `isa().bits` with ARM64 exclusive loops (`LoadExclusive`/`StoreReleaseExclusive`), spilling `RC_HALF` into `StripedMap<SideTable>` (64 stripes on macOS/sim, 8 stripes on iOS device).
- `SideTable` stripes hold `spinlock_t`, `RefcountMap`, and `weak_table_t`. `storeWeak` locks two stripes in address order (`SideTable::lockTwo`) to prevent AB-BA deadlock; `objc_initWeak`/`objc_destroyWeak` are safe against concurrent deallocation zeroing, NOT concurrent writes to the same weak variable (`NSObject.mm:502-540`).
- `AutoreleasePoolPage` uses a per-thread doubly-linked page stack with `EMPTY_POOL_PLACEHOLDER` avoiding page allocation for empty pools, pointer deduplication, and TLS `ReturnAutoreleaseInfo` handoff (`NSObject.mm:760, 913-952, 1290-1316`).

## 3. ARM64 Method Cache, Ptrauth, and Known-Class CFI

Source evidence:
- `runtime/Messengers.subproj/objc-msg-arm64.s` (L48-74, L133-866)
- `runtime/objc-cache.mm` (L111-156, L274-582, L1082-1376)
- `runtime/objc-runtime-new.mm` (L675, L7660-7666)

Key findings:
- `objc_msgSend` / `objc_msgSendSuper2` perform lock-free cache lookup protected by `task_restartable_ranges_register` (`_objc_restartableRanges`) so old bucket tables can be reclaimed safely without locking readers.
- On `arm64e`, pointer authentication signs/authenticates `isa`, tagged-pointer table entries, `superclass`, cached IMPs (`buckets_base ^ sel ^ cls`), preopt cache pointers, `class_ro_t*`, `class_rw_t*`, `method_list_t*`, and `Method` handles.
- **Known-class CFI** (`checkIsKnownClass`, `objc-runtime-new.mm:7660-7666`): `lookUpImpOrForward` aborts if a class was not loaded from Mach-O `__objc_classlist` or created via `objc_allocateClassPair` / `objc_initializeClassPair` / `objc_duplicateClass` / `objc_readClassPair`.

## 4. Public vs Private Runtime Boundary for Awl

- **Permitted public APIs**: `objc_msgSend`, `objc_msgSendSuper2`, `objc_retain`, `objc_release`, `objc_autorelease`, `objc_retainBlock`, `objc_storeStrong`, `objc_autoreleaseReturnValue`, `objc_retainAutoreleasedReturnValue`, `objc_claimAutoreleasedReturnValue`, `objc_unsafeClaimAutoreleasedReturnValue`, `objc_initWeak`, `objc_storeWeak`, `objc_loadWeakRetained`, `objc_destroyWeak`, `objc_autoreleasePoolPush`/`Pop`, `objc_allocateClassPair`, `objc_registerClassPair`, `class_addMethod`, `class_addIvar`, `class_addProtocol`, `objc_getClass`, `sel_registerName`, `objc_alloc`, `objc_alloc_init`.
- **Forbidden private internals**: `isa_t` bitfields, tagged-pointer obfuscator/tables, `SideTable`, `weak_table_t`, `AutoreleasePoolPage`, `cache_t`, `class_rw_t`, `class_data_bits_t`, `_objc_realizeClassFromSwift` (documented in `runtime/runtime.h:1810-1818` as changing without notice).
