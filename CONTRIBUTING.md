# Contributing to Awl

## Engineering Standards

1. Evidence first: verify claims against source code, tests, or measured data.
2. Data structures first: define ownership, lifetimes, and invariants before
   adding helper layers.
3. No Rust or Zig in the production compiler, runtime, or developer toolchain.
4. No `swiftc` transpilation in `awlc`.
5. Every language or compiler change requires positive and negative tests.
6. Every commit must pass `scripts/check-commits` (Conventional Commits without
   scopes).

## Verification Before Commit

1. Inspect `git status` and `git diff --staged`.
2. Build affected targets with CMake and Ninja.
3. Run unit, conformance, negative, and relevant sanitizer tests.
4. Run `scripts/check-commits` and `scripts/audit-history`.
