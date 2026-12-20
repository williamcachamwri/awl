# 03. Type System and Local Bidirectional Inference

## 3.1 Built-in Primitive Types

| Awl Type | Representation | Size (ARM64) | Alignment | Notes |
|---|---|---:|---:|---|
| `Void` | Empty unit | 0 | 1 | Function return unit |
| `Bool` | 1-bit logical (`0` or `1`) | 1 | 1 | Distinct from integers |
| `Int8`, `Int16`, `Int32`, `Int64` | Two's-complement signed integer | 1, 2, 4, 8 | 1, 2, 4, 8 | Checked overflow by default |
| `UInt8`, `UInt16`, `UInt32`, `UInt64` | Unsigned integer | 1, 2, 4, 8 | 1, 2, 4, 8 | Checked overflow by default |
| `Int`, `UInt` | Pointer-width integer (`Int64`/`UInt64` on ARM64) | 8 | 8 | Distinct nominal types from `Int64`/`UInt64` or explicit alias per target ABI |
| `Float32`, `Float64` | IEEE 754 binary32 / binary64 | 4, 8 | 4, 8 | No implicit float-int widening |
| `String` | UTF-8 value string (SSO + heap buffer) | 16 (planned) | 8 | Core stdlib type |

No implicit numeric widening, narrowing, or `Int` <-> `Float` conversions exist.
Explicit conversion constructors (`Float64(x)`, `Int64(x)`) are required.

## 3.2 Composite Types

- **Structs (`struct`)**: Value types with deterministic field layout,
  copyable by default unless marked `noncopyable`.
- **Classes (`class`)**: Heap-allocated reference-counted reference types;
  single inheritance; `@objc` classes inherit Objective-C runtime dispatch and
  layout compatibility.
- **Enums (`enum`)**: Tagged algebraic sum types (discriminant + payload union).
- **Optionals (`T?`)**: Canonical enum `Optional<T>` with niche optimization
  for non-null pointers/references (`Class?` has pointer size with `0` as `nil`).
- **Protocols (`protocol`)**: Structural or nominal behavioral interfaces;
  static generic constraints (`<T: Shape>`) use compile-time specialization or
  explicit witness passing; boxed existentials require explicit opt-in (`any P`)
  so hidden heap boxing does not occur silently.
- **Functions and Closures**: First-class typed callables `(A, B) -> R` and
  `(A, B) throws(E) -> R`.
- **Typed Errors**: Functions specify `throws(E)` (typed error, returned in
  register/stack error slot without mandatory heap allocation) or `throws`
  (erased error wrapper at FFI/NSError boundaries).

## 3.3 Local Bidirectional Type Checking (Anti-Exponential Design)

To eliminate Swift's measured exponential overload backtracking (reproduced at
2,588 ms for a 16-term overloaded `+` chain in Swift 6.4):

1. **No global multi-expression constraint solver.** Type inference operates
   strictly locally via bidirectional synthesis (`=>`) and checking (`<=`) in a
   single deterministic traversal per expression.
2. **Literal defaulting is immediate and contextual**:
   - Under an expected numeric type `T`, an integer/float literal checks
     directly against `T` (with compile-time range validation).
   - Without an expected type, integer literals synthesize `Int` and float
     literals synthesize `Float64` immediately - never creating open
     disjunction chains across binary operators.
3. **Deterministic overload resolution**:
   - Candidate filtering checks exact arity and argument labels first.
   - Arguments synthesize or check independently without cross-operator
     backtracking.
   - If more than one overload still matches after exact-match filtering, the
     compiler emits an immediate ambiguity diagnostic naming the candidates
     rather than searching exponentially.
4. **Hard recursion and instantiation bounds**:
   - Type resolution recursion depth: capped at `128`.
   - Generic instantiation depth: capped at `64`.
   - Cycle detection rejects infinite recursive value structs (`struct A { var a: A }`)
     before layout computation.
5. **Interned immutable `TypeId`**:
   - Every canonical type is interned in a flat arena indexed by 32-bit `TypeId`,
     making type equality an O(1) integer comparison.
