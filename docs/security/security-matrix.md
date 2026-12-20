# Security Matrix

Tracks concrete security findings, vulnerabilities, and hardening items discovered
during Awl design, implementation, fuzzing, and auditing (Section 33 & Section 56).

No finding may be marked `Resolved` without a minimized regression test and
observed passing validation.

| Finding ID | Finding | Severity | Affected Subsystem | Source Location | Reproduction | Root Cause | Fix | Regression Test | Validation Result | Status |
|---|---|---|---|---|---|---|---|---|---|---|
| SEC-001 | Apple Clang lacks `libclang_rt.fuzzer_osx.a` for coverage-guided fuzzing | Medium | Build / Fuzzing | Host Xcode 27.0 toolchain | `clang++ -fsanitize=fuzzer f.cpp` | Xcode omits libFuzzer runtime archive | Use Homebrew LLVM 23.1.7 `clang++` with `-isysroot` for fuzz preset | Planned `tests/fuzz/` | Verified live with `-fsanitize=fuzzer,address -runs=10` | Mitigated (awaiting fuzz targets) |
| SEC-002 | Untrusted CI cache & pull_request_target exposure risk | High | CI/CD | `.github/workflows/` (planned) | Threat analysis | Shared caches or privileged fork triggers | Strict read-only `GITHUB_TOKEN`, SHA-pinned actions, no `pull_request_target` on untrusted code | Workflow lint check (planned) | Pending CI creation | Open |
