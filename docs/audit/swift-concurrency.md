# Swift Concurrency Audit

- Repositories: `swiftlang/swift` (`d828c4d4`), `swiftlang/swift-evolution` (`3c838486`)
- Inspected files: `stdlib/public/Concurrency/{Task.cpp,Actor.cpp,ExecutorImpl.swift}`, `proposals/{0304-structured-concurrency,0306-actors,0414-region-based-isolation}.md`, `lib/SILOptimizer/Mandatory/SendNonSendable.cpp`.

## Identified Weaknesses

1. **Per-wakeup heap allocation in actors**: Every `Idle -> Scheduled` transition and priority escalation heap-allocates a `ProcessOutOfLineJob` via `swift_cxx_newObject<ProcessOutOfLineJob>` (`Actor.cpp:1606`) and frees it on drain (`L1998`).
2. **Actor object inflation & state machine complexity**: Every `DefaultActor` adds `12` words (96 bytes on 64-bit, `MetadataValues.h:59`, `Actor.cpp:1349`), 16-byte double-word atomic `ActiveActorStatus`, ptrauth `FirstJob`, stealer jobs with acknowledged priority overhang (`L1761-1768`), and `TODO` no-ops in `swift_executor_escalate` for `MainActor` (`L2918-2921`).
3. **Retrofitted region-isolation complexity**: Closing the `Sendable` ergonomics gap (SE-0414) required 5,820 LOC in `SendNonSendable.cpp` alone on top of SIL.
4. **Actor reentrancy hazards (SE-0306)**: Mandatory reentrancy across every `await` breaks object invariants silently unless developers manually re-check state after every suspension.

## Existing Mitigations

- Tail-allocated task slabs (`initialSlabSize = 512`, `Task.cpp:1833-1896`), `alloca` inline execution (`swift_task_run_inline`, `L2231-2244`), header/footer cache-line padding on `DefaultActorImpl` (`Actor.cpp:1322-1404`), and tail-call inline executor hopping (`swift_task_switchImpl`, `L2614-2692`).

## Awl Design Decisions

- Back structured tasks and `@MainActor` directly on Apple's `libdispatch` queues (zero custom OS scheduler).
- Embed intrusive scheduler queue links inside actor structs to eliminate per-wakeup `ProcessOutOfLineJob` heap allocations.
- Leverage Awl's native ownership (`move` unique ownership transfer) to allow transferring uniquely owned non-shared values across tasks without a 5.8K LOC post-hoc region solver.
