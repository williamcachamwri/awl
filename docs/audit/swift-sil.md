# Swift SIL and Optimization Pipeline Audit

- Repository: `swiftlang/swift` (`d828c4d4`)
- Inspected files: `lib/SIL/Verifier/{SILOwnershipVerifier.cpp,LinearLifetimeChecker.cpp,MemoryLifetimeVerifier.cpp,FlowSensitiveVerifier.cpp,SILVerifier.cpp}`, `lib/SILGen/{ManagedValue.h,Cleanup.h}`, `lib/SILOptimizer/Mandatory/{SILGenCleanup.cpp,OwnershipModelEliminator.cpp,LexicalLifetimeEliminator.cpp,MoveOnlyChecker.cpp,AccessEnforcementSelection.cpp,SendNonSendable.cpp}`, `lib/SILOptimizer/ARC/{ARCSequenceOpts.cpp,GlobalARCSequenceDataflow.cpp,RefCountState.h}`.

## Identified Weaknesses

1. **Dual OSSA / non-OSSA IR split**: `OwnershipModelEliminator.cpp:912-961` lowers OSSA into raw `strong_retain`/`strong_release`, maintaining two distinct optimizer worlds and 12,499 LOC of SIL verification (`lib/SIL/Verifier/`).
2. **Retrofitted move-only / consume checking complexity**: Because SILGen emits copyable/wrapped values first, enforcing `~Copyable` and `consume` requires >14,000 LOC across duplicated object and address checkers (`MoveOnlyAddressCheckerUtils.cpp` 4,717 LOC, `ConsumeOperatorCopyableAddressesChecker.cpp` 2,691 LOC, etc.).
3. **Quadratic legacy ARC optimizer that skips OSSA and large functions**:
   - `ARCSequenceOpts::run()` (`ARCSequenceOpts.cpp:251-253`) bails immediately on OSSA (`if (F->hasOwnership()) return;`).
   - `GlobalARCSequenceDataflow.cpp:83-118` scans all tracked refcount entries per instruction (`O(|insts| * |tracked RCs|)`).
   - `ARCSequenceOpts.cpp:255-264` silently skips functions exceeding `10,000` instructions, leaving unoptimized retain/release traffic in large generated/UI functions.
4. **Live Swift 6.4 evidence**: On `05_arc_objects.swift`, even at `-O`, Swift retains **5 `_swift_retain` + 6 `_swift_release`** call sites on a read-only linked-list traversal (`56.94 ms` runtime).

## Existing Mitigations

- `LinearLifetimeChecker` (`LinearLifetimeChecker.cpp:15-19`) enforces single-consumption and joint-postdomination in OSSA.
- Loop-region ARC summarization (`LoopARCPairingContext`, `ARCSequenceOpts.cpp:103-164`) summarizes inner loops for outer passes.

## Awl Design Decisions

- Single ownership-aware SSA IR (`Awl IR`) with no raw/OSSA split; borrow parameters (`borrow T`) suppress retain/release at IR generation time rather than emitting redundant pairs and attempting `O(N^2)` dataflow elimination later.
- Delegate ObjC-side ARC contraction to LLVM's audited `ObjCARCExpandPass` -> `ObjCARCOptPass` -> `ObjCARCContractPass`.
