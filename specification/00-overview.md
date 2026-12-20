# Awl Language Specification - Overview

Specification version: `0.1.0-draft`
Status: Specified (draft; tracks implementation in `docs/development/implementation-matrix.md`)

## Scope

Awl is an independently compiled native application programming language
targeting Apple Silicon `macOS` and `iOS` applications.

Design invariants:

1. One coherent grammar with deterministic Pratt expression precedence and
   explicit newline statement termination rules.
2. Local bidirectional type checking without global exponential overload
   backtracking.
3. Explicit ownership and borrowing integrated with ARC for Objective-C and
   Apple framework interoperability.
4. Progressive formal verification: ordinary safe code enforces memory safety
   and trapping arithmetic checks; `verified` functions discharge explicit
   contracts over Awl IR without forcing proofs on ordinary UI code.
5. Explicit `unsafe` blocks and foreign boundaries; unsafe code never silently
   weakens static guarantees of unrelated safe code.

## Specification Structure

- `01-lexical.md` - UTF-8 encoding, whitespace, comments, tokens, keywords, literals
- `02-syntax.md` - EBNF grammar, operator precedence, declarations, statements, expressions
- `03-types.md` - Primitive, value, reference, optional, enum, protocol, generic, error types, and local bidirectional inference
- `04-ownership.md` - Ownership, borrowing, lifetimes, initialization, destruction, ARC interactions
- `05-semantics.md` - Name resolution, scopes, static/dynamic semantics, arithmetic, overflow, dispatch, unsafe/UB boundaries
- `06-ir.md` - Awl typed SSA IR, ownership representation, verifier invariants
- `07-abi.md` - ARM64 Darwin calling conventions, struct layout, symbol mangling, C ABI
- `08-objc-interop.md` - Objective-C classes, selectors, protocols, blocks, ARC bridging, SDK importing
- `09-verification.md` - Formal semantics subset, contracts, VCs, TCB, FFI axioms
- `10-concurrency.md` - Async/await, structured tasks, cancellation, `@MainActor`, isolation
- `11-stdlib.md` - Core value types, strings, Unicode, collections, errors, Foundation bridging
