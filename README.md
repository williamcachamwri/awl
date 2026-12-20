# Awl

Awl is an independently compiled native programming language for Apple
application development (`macOS` and `iOS` on Apple Silicon).

- Source extension: `.awl`
- Compiler executable: `awlc`
- Developer toolchain executable: `awl`
- Implementation languages: C++20 (compiler and tooling), C17 (low-level
  runtime), Objective-C++ (Apple platform interoperability)
- Production toolchain constraint: no Rust, no Zig, no `swiftc` transpilation

## Current Status

Status: Milestone 0 (Research, upstream source audits, Swift baseline
benchmarks, specification, threat model, architecture decisions, and CI setup).

Nothing in this README claims features that are not yet implemented and tested.
Track concrete feature and milestone status in:

- `docs/development/environment.md`
- `docs/development/implementation-matrix.md`
- `docs/development/commit-compliance-matrix.md`
- `docs/audit/coverage.md`

## License

Apache License 2.0 with LLVM Exceptions. See `LICENSE`.
