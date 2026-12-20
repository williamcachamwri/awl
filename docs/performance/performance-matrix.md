# Performance Matrix

Tracks reproducible Swift baseline vs Awl measurements on identical hardware,
SDK, optimization level, and functionality (Section 38, 39 & 56).

No Awl improvement may be claimed before both equivalent implementations compile,
pass identical functional checks, and are measured across repeated samples.

| Metric | Swift Baseline | Awl Measurement | Environment | Methodology | Raw Data | Observed Improvement | Variance | Remaining Limitations |
|---|---|---|---|---|---|---|---|---|
| Clean compile (minimal executable, `-O0` / `-O`) | Measuring | Not started | Apple M1, 8 GiB, macOS 27.2.1, Xcode 27.0 | 10 runs after 2 warmups, median wall ms + peak RSS | Pending | N/A | Pending | Awl Milestone 1 not built yet |
| Clean compile (type-checker stress workload) | Measuring | Not started | Same | Same | Pending | N/A | Pending | Awl Milestone 2 not built yet |
| Clean compile (multi-file generic workload) | Measuring | Not started | Same | Same | Pending | N/A | Pending | Awl Milestone 2 not built yet |
| Incremental single-file rebuild | Measuring | Not started | Same | Same | Pending | N/A | Pending | Awl build system pending |
| Runtime compute + ARC retain/release workload | Measuring | Not started | Same | Same | Pending | N/A | Pending | Awl Milestone 3 not built yet |
| Minimal AppKit binary size & launch overhead | Measuring | Not started | Same | Same | Pending | N/A | Pending | Awl Milestone 4 not built yet |
