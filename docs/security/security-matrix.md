# Security Matrix

Tracks concrete security findings, vulnerabilities, and hardening items discovered
during Awl design, implementation, fuzzing, and auditing (Section 33 & Section 56).

No finding may be marked `Resolved` without a minimized regression test and
observed passing validation.

| Finding ID | Finding | Severity | Affected Subsystem | Source Location | Reproduction | Root Cause | Fix | Regression Test | Validation Result | Status |
|---|---|---|---|---|---|---|---|---|---|---|
| SEC-001 | Apple Clang lacks `libclang_rt.fuzzer_osx.a` for coverage-guided fuzzing | Medium | Build / Fuzzing | Host Xcode 27.0 toolchain | `clang++ -fsanitize=fuzzer f.cpp` | Xcode omits libFuzzer runtime archive | Use Homebrew LLVM 23.1.7 `clang++` with `-isysroot` via `scripts/run-fuzzers` | `tests/fuzz/fuzz_pipeline.cpp` | Verified live: 5,000 + 2,000 runs under `-fsanitize=fuzzer,address,undefined`, 3,476 edges, 0 crashes | Tested |
| SEC-002 | Untrusted CI cache & pull_request_target exposure risk | High | CI/CD | `.github/workflows/{commits,ci,sanitizers}.yml` | Threat analysis | Shared caches or privileged fork triggers | Strict `contents: read`, SHA-pinned `actions/checkout@11d5960a326750d5838078e36cf38b85af677262`, no `pull_request_target`, bootstrap toolchain check | Workflow files + bootstrap ban check | Implemented locally; remote GitHub Actions run pending | Implemented |
