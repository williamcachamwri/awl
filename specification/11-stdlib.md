# 11. Standard Library Specification

## 11.1 Design Principles

- Compact, dead-strippable, zero mandatory background threads or global static
  constructors at startup.
- Reuse Apple `Foundation` / `CoreFoundation` where platform semantics are
  authoritative (locale, calendar/dates, URLs, networking, filesystem metadata)
  rather than duplicating platform databases.
- Checked indexing and explicit UTF-8 validation by default; unchecked access
  confined to `unsafe`.

## 11.2 Core Modules

- `Awl.Core`: Primitive types (`Int*`, `UInt*`, `Float*`, `Bool`, `Void`),
  `Optional<T>`, `Result<T, E>`, checked/wrapping arithmetic, panic/trap hooks.
- `Awl.Memory`: Owned buffers, slices (`Slice<T>`), `noncopyable` resource
  handles, explicit raw pointers (`UnsafePointer<T>`, `UnsafeMutablePointer<T>`).
- `Awl.Text`: UTF-8 `String` (small-string inline optimization up to 15 bytes +
  copy-on-write heap storage), byte/scalar/UTF-8 validation, explicit
  zero-copy/explicitly-marked `NSString` bridging (no silent O(N) bridging).
- `Awl.Collections`: `Array<T>` (contiguous COW buffer with move-aware unique
  mutation), `Dictionary<K, V>`, `Set<T>`, deterministic iterators.
- `Awl.IO`: File handles (`noncopyable`), path validation, bounded reads.
- `Awl.Concurrency`: `Task`, `TaskGroup`, cancellation token, `@MainActor`.
- `Awl.Diagnostics`: Assertion helpers, formatted debug output, panic backtrace
  hooks.

## 11.3 String and Bridging Rules

- All `String` values hold valid UTF-8. Decoding untrusted bytes uses explicit
  failable `String.fromUTF8(bytes)` rather than silently accepting invalid UTF-8.
- Bridging between Awl `String` and `NSString` is explicit (`toNSString()`,
  `String(nsString:)`) or clearly annotated at imported SDK boundaries so
  O(N) UTF-8 <-> UTF-16 conversions never hide inside tight loops.
