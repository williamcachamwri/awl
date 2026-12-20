# 05. Static and Dynamic Semantics

## 5.1 Scopes and Name Resolution

- Lexical block scoping; inner declarations may shadow outer locals only in
  nested blocks, not duplicate declarations in the same block.
- Top-level declarations inside a module are mutually visible (order-independent
  declaration collection before body type checking).
- Access control: `private` (enclosing declaration/file), `internal` (module,
  default), `public` (exported module interface).

## 5.2 Integer Arithmetic and Overflow

- `+`, `-`, `*`: Checked signed/unsigned arithmetic. Overflow traps
  deterministically (LLVM `sadd.with.overflow` / `uadd.with.overflow` -> trap
  with diagnostic/abort in safe mode; proof obligation in `verified` mode).
- `/` and `%`: Division by zero and signed `MIN / -1` trap deterministically in
  safe mode and generate proof obligations in `verified` mode.
- `&+`, `&-`, `&*`: Explicit two's-complement wrapping arithmetic (never traps).
- Shift counts `< 0` or `>= bitwidth` trap deterministically in safe mode (no
  C-style undefined behavior).

## 5.3 Floating-Point Behavior

- IEEE 754 `Float32` and `Float64` round-to-nearest-even.
- No implicit fast-math reassociation; floating-point arithmetic preserves IEEE
  754 semantics unless explicitly opted in.

## 5.4 Dispatch Model

Exactly three dispatch mechanisms (no redundant overlapping keywords):

1. **Static dispatch (default)**: Free functions, struct/enum methods, `final`
   class methods, specialized generic calls. Direct symbol call.
2. **Virtual dispatch**: Non-`final` Awl `class` methods and protocol witness
   calls. Single vtable/witness table lookup.
3. **Objective-C dynamic dispatch (`dynamic` on `@objc` classes)**: Lowered to
   `objc_msgSend` / `objc_msgSendSuper2` with registered selectors.

## 5.5 Unsafe Code and Undefined Behavior Boundaries

`unsafe { ... }` is required for:

- Raw pointer dereference or pointer arithmetic.
- Unchecked FFI calls marked `extern` without verified wrappers.
- Calling `assume <cond>` inside verified code (recorded as an explicit TCB
  axiom in the verification report).

Undefined behavior is prohibited in safe Awl. Any UB occurring inside safe code
without an active `unsafe` block is a compiler or runtime bug.
