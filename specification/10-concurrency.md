# 10. Application-Oriented Concurrency

## 10.1 Design Goals

Address Swift concurrency usability and overhead issues without sacrificing
data-race safety:

1. Reuse Apple's proven scheduling primitives (`libdispatch` / GCD main queue
   and global concurrent queues) rather than building an unjustified custom
   kernel/user-space scheduler.
2. Optimize non-suspending `async` fast paths so synchronous completions avoid
   heap frame allocation where escape analysis proves no suspension occurs.
3. Make `@MainActor` isolation explicit and cheap for AppKit/UIKit state.
4. Keep isolation boundaries predictable: `actor` types and `@MainActor`
   classes serialize mutable state; cross-isolation transfers require either
   immutable copyable values, `move` transfer of unique owned values, or
   explicitly synchronized handles.

## 10.2 Core Constructs

- `async func` and `await`: Structured suspension points with deterministic
  cancellation checks and cleanup (`defer` / `deinit`) on error or cancel.
- Structured `TaskGroup`: Child tasks cannot outlive their lexical group scope;
  parent cancellation propagates down the task tree before the group exits.
- `@MainActor`: Statically restricts access to AppKit/UIKit views and models to
  the main queue; runtime debug assertion verifies `dispatch_assert_queue(main)`
  at foreign Objective-C callback entrypoints.
- Foreign callbacks: C function pointers and Objective-C completion blocks
  cross an explicit trust boundary; Awl requires explicit main-actor hopping or
  ownership transfer when resuming from foreign threads.

## 10.3 Explicitly Documented Limitations

- Static data-race freedom does NOT guarantee deadlock freedom or absence of
  priority inversion.
- Actor reentrancy across `await` suspension points is explicit: callers must
  not assume actor invariants remain unchanged across an `await`.
