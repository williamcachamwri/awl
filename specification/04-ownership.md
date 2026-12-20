# 04. Ownership, Borrowing, Lifetimes, and ARC

## 4.1 Ownership Principles

Awl separates value ownership from reference counting while keeping ordinary
application code ergonomic:

- **Owned (`move` / default binding)**: Unique owner responsible for running
  `deinit` / releasing resources when the value leaves scope.
- **Immutable Borrow (`borrow T`)**: Read-only non-owning view guaranteed live
  for the duration of the call/scope. Zero retain/release traffic.
- **Mutable Exclusive Borrow (`inout T`)**: Exclusive read-write borrow; no
  other active borrow (shared or mutable) of the same place may overlap.
- **Copyable vs `noncopyable`**: Primitive types and plain value structs are
  copyable by default; resource handles (`FileHandle`, `Buffer`, unique
  locks) declare `noncopyable` so use-after-move is rejected statically.
- **Shared References (`class` / `@objc class`)**: Reference-counted heap
  objects. Passing a `class` parameter as `borrow` suppresses retain/release at
  call boundaries and loop traversals.
- **Weak References (`weak var`)**: Zeroing weak references backed by the
  runtime weak table (or `objc_initWeak`/`objc_loadWeakRetained` for `@objc`).

## 4.2 Statically Rejected Memory Errors (Safe Mode)

In safe Awl (outside `unsafe { ... }`), ownership and definite-initialization
analysis on Awl IR MUST reject:

1. Use after move (of `noncopyable` values or explicitly `move`d bindings).
2. Double move / double destruction.
3. Reading uninitialized or partially initialized variables/fields.
4. Overlapping `inout` + `borrow` or `inout` + `inout` borrows of the same
   root binding or overlapping projection path.
5. Escaping borrows (returning a `borrow` reference whose origin is a local
   stack binding, or storing a `borrow` in an escaping closure/field).
6. Mutating a `let` binding or mutating through a `borrow` parameter.

## 4.3 Honesty About Non-Goals of Static Ownership

- Reference counting (`class` / `@objc class`) can still form retain cycles at
  runtime. Static ownership eliminates use-after-free and redundant ARC traffic,
  NOT every possible memory leak.
- Awl provides best-effort static diagnostics for obvious self-capturing
  strong closure cycles, never claiming complete static cycle detection.

## 4.4 ARC Optimization Correctness Rule

An ARC optimization pass (retain/release elimination, contraction, borrow
propagation, stack promotion) is legal ONLY when:

1. The object cannot be observed destroyed earlier than its last use (including
   through weak references, `deinit` side effects, or Objective-C associated
   objects).
2. Cross-thread transfers preserve release-acquire synchronization before
   deallocation.
3. Autorelease pool boundaries around Objective-C calls remain intact.
