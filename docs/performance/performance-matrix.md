# Performance Matrix

Tracks reproducible Swift 6.4 baseline vs Awl measurements on identical hardware
(Apple M1, 8 GiB RAM, macOS 27.2.1, Xcode 27.0 `MacOSX27.0.sdk`, `arm64`).

Raw baseline data: `benchmarks/results/swift-6.4-baseline.json`.
No Awl improvement is claimed until equivalent Awl workloads pass identical
functional checks and are measured with the same harness.

| Metric | Swift 6.4 Baseline | Awl Measurement | Environment | Methodology | Raw Data | Observed Improvement | Variance (Stdev) | Remaining Limitations |
|---|---|---|---|---|---|---|---|---|
| Empty `-typecheck` startup | 137.5 ms / 42.6 MB RSS | Not started | M1, macOS 27.2.1 | 2 warmups, 5 samples | `swift-6.4-baseline.json` | Pending | Measured in JSON | Awl Milestone 1 pending |
| Minimal executable (`-Onone` / `-O`) | 290.2 ms / 321.1 ms; 77.3 / 84.9 MB; 52.2 / 33.9 KB | Not started | M1, macOS 27.2.1 | 2 warmups, 5 samples | `swift-6.4-baseline.json` | Pending | Measured in JSON | Awl Milestone 1 pending |
| Prime count compute (`-Onone` / `-O`) | Compile 310.7 / 305.0 ms; Run 28.44 / 12.72 ms | Not started | M1, macOS 27.2.1 | 2 warmups, 5 samples | `swift-6.4-baseline.json` | Pending | Measured in JSON | Awl Milestone 1 pending |
| Overloaded `+` chain (`N=16` `-typecheck`) | 2,587.9 ms / 71.8 MB RSS (exponential) | Not started | M1, macOS 27.2.1 | Single timed sweep `N=4..16` | `swift-6.4-baseline.json` | Pending | N/A (sweep) | Awl Milestone 2 pending |
| Existential vs concrete dispatch (`-Onone` / `-O`) | Run 309.98 ms / 14.45 ms | Not started | M1, macOS 27.2.1 | 2 warmups, 5 samples | `swift-6.4-baseline.json` | Pending | Measured in JSON | Awl Milestone 2 pending |
| Class list ARC traversal (`-Onone` / `-O`) | Run 99.42 / 56.94 ms; 13/12 and 5/6 retain/release sites | Not started | M1, macOS 27.2.1 | 2 warmups, 5 samples + `otool -tV` | `swift-6.4-baseline.json` | Pending | Measured in JSON | Awl Milestone 3 pending |
| 20-file clean / leaf edit / shared struct edit | 471.0 / 215.6 / 539.7 ms (`-Onone`) | Not started | M1, macOS 27.2.1 | 3-5 samples | `swift-6.4-baseline.json` | Pending | Measured in JSON | Awl build system pending |
| Minimal AppKit compile (`-Onone` / `-O`) | 385.8 / 390.8 ms; 184.9 / 184.1 MB RSS | Not started | M1, macOS 27.2.1 | 2 warmups, 5 samples | `swift-6.4-baseline.json` | Pending | Measured in JSON | Awl Milestone 4 pending |
