# Swift Runtime Audit

- Repository: `swiftlang/swift` (`d828c4d4`)
- Inspected files: `stdlib/public/runtime/{HeapObject.cpp,Metadata.cpp,Casting.cpp}`, `docs/ABI/TypeLayout.rst`.

## Identified Weaknesses

1. **Permanent metadata pool leaks**: `MetadataAllocator::Deallocate` (`Metadata.cpp:8861-8889`) reclaims freed metadata only when the block sits at the exact top of the global bump pool; otherwise it leaks dirty heap pages permanently.
2. **Global runtime metadata cache contention & dirty memory**: Generic instantiations, tuples, functions, existentials, and variadic packs allocate into global concurrent caches (`Metadata.cpp:166-216, 781-862, 5861-5960`).
3. **Existential container boxing**: `OpaqueExistentialContainer` (`TypeLayout.rst:263-280`) holds 3 inline words + `Metadata *` + witness pointers; any value > 3 words or over-aligned heap-allocates and dispatches copies through Value Witness Tables. Live Swift 6.4 measurement (`04_generics_existentials.swift`): `309.98 ms` in `-Onone` vs `14.45 ms` in `-O` (**21.5x** debug penalty).
4. **Dynamic cast & type-name lock overhead**: `Casting.cpp:140-245` acquires `TypeNameCacheLock` twice on misses and leaks `malloc`'d name strings permanently; `_conformsToProtocols` (`L629-680`) scans protocol conformances linearly.
5. **HeapObject & ObjC fallback overhead**: 2-word header + side-table allocation for weak/overflow refcounts + atomic Instruments swizzle checks (`HeapObject.cpp:143-175, 1030-1042, 1324`).

## Existing Mitigations

- `SWIFT_REFCOUNT_CC_PRESERVEMOST`, `SWIFT_MUSTTAIL` swizzle adapters, `canBeFreedNow()` relaxed fast path, stack/immortal object promotion (`HeapObject.cpp:65-161, 365-427, 1156-1232`), and prespecialized metadata consume-load fast path (`Metadata.cpp:781-829`).

## Awl Design Decisions

- Monomorphized generics + explicit opt-in fat-pointer protocol objects `(data_ptr, vtable_ptr)` with zero mandatory runtime `MetadataAllocator` or VWT per type.
- Minimal modular C17 runtime (`awl-core`, `awl-object`, `awl-objc`) with zero global constructors, selective opt-in reflection metadata, and direct linkage to Apple `libobjc.A.dylib` for `@objc` classes.
