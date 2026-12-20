# Swift ABI and Interoperability Audit

- Repository: `swiftlang/swift` (`d828c4d4`)
- Inspected files: `docs/ABI/{CallingConventionSummary.rst,CallingConvention.rst,TypeLayout.rst,TypeMetadata.rst}`, `include/swift/ABI/ValueWitness.def`, `lib/ClangImporter/{ImporterImpl.h,ClangImporter.cpp,SwiftLookupTable.h,ClangModuleDependencyScanner.cpp}`, `lib/IRGen/GenObjC.cpp`.

## Key Findings

1. **Calling convention strengths worth keeping**:
   - Dedicated callee-saved registers (`self`/`context` in `x20`, `error` in `x21`, `async` context in `x22` on ARM64) and 4-register aggregate returns (`CallingConventionSummary.rst:49-56`, `CallingConvention.rst:469-484`).
   - Niche / extra-inhabitant enum packing (`TypeLayout.rst:109-255`) making `Optional<Ref>` zero-cost.
2. **Resilience / library-evolution overhead**:
   - Resilient ABI mandates Value Witness Tables (`ValueWitness.def:99-183`), indirect field offset vectors (`TypeMetadata.rst:77-80`), a 4-state metadata completion state machine (`L531-640`), and coroutine accessors (`_read`/`_modify`).
   - Struct tail-padding reuse (`TypeLayout.rst:13-16, 42-49`) breaks C struct layout compatibility unless explicitly bridged.
3. **ClangImporter & ObjC bridging weight**:
   - `lib/ClangImporter/` totals **57,127 LOC** embedding a live `clang::CompilerInstance` with 10+ `ImportTypeKind` context modes (`ImporterImpl.h:121-170, 675-698`).
   - `GenObjC.cpp` emits uncached partial-application forwarder thunks (`L913-1020`) and post-hoc LLVM constant patching over Clang protocol objects (`L554-605`).
4. **Compatibility boundary**:
   - Source compatibility, module compatibility, C ABI compatibility, Objective-C ABI compatibility, and Swift binary ABI compatibility are five distinct layers.
   - Objective-C ABI compatibility does NOT grant Swift binary ABI compatibility or direct SwiftUI support. Swift-only frameworks require explicit C or `@objc` bridge modules; `awlc` NEVER invokes `swiftc` to compile `.awl` source.
