# Performance Matrix

Tracks reproducible Swift 6.4 (`swiftlang-6.4.0.23.5`) vs Awl (`awlc 0.1.0-alpha`,
LLVM 23.1.7) measurements on identical hardware (Apple M1, 8 GiB RAM, macOS
27.2.1, Xcode 27.0 `MacOSX27.0.sdk`, `arm64`).

Raw data:
- Swift baseline: `benchmarks/results/swift-6.4-baseline.json`
- Head-to-head equivalent workloads: `benchmarks/results/awl-vs-swift-6.4.json`

| Metric | Swift 6.4 Baseline | Awl (`awlc` 0.1.0) | Environment | Methodology | Raw Data | Observed Delta | Remaining Limitations |
|---|---|---|---|---|---|---|---|
| Empty typecheck startup | 147.1 ms / 42.6 MB RSS | **20.6 ms / 21.3 MB RSS** | M1, macOS 27.2.1 | 2 warmups, 5 samples | `awl-vs-swift-6.4.json` | **-86.0% time, -49.9% RSS** | Awl does not yet load a large default stdlib |
| `01_minimal` Debug (`-Onone` / `-O0`) | Compile 246.9 ms, 77.2 MB, 52.2 KB; Run **7.35 ms** | Compile **61.6 ms, 33.2 MB, 33.7 KB**; Run 8.68 ms | M1, macOS 27.2.1 | 2 warmups, 5 samples | `awl-vs-swift-6.4.json` | **-75.0% compile, -57.0% RSS, -35.5% size**; Run +18.1% (Swift faster on trivial launch noise) | Small absolute launch jitter (~1.3 ms) |
| `01_minimal` Release (`-O` / `-O2`) | Compile 304.9 ms, 84.9 MB, 33.9 KB; Run 8.24 ms | Compile **62.9 ms, 36.8 MB, 16.9 KB**; Run **7.10 ms** | M1, macOS 27.2.1 | 2 warmups, 5 samples | `awl-vs-swift-6.4.json` | **-79.4% compile, -56.7% RSS, -50.3% size, -13.9% run** | Minimal workload |
| `02_arith_loop` (200k primes) Debug | Compile 296.7 ms, 109.7 MB; Run 27.07 ms | Compile **60.5 ms, 33.2 MB**; Run **22.12 ms** | M1, macOS 27.2.1 | 2 warmups, 5 samples | `awl-vs-swift-6.4.json` | **-79.6% compile, -69.8% RSS, -18.3% run** | Checked overflow enabled in both |
| `02_arith_loop` (200k primes) Release | Compile 317.4 ms, 114.9 MB; Run 13.89 ms | Compile **74.6 ms, 41.2 MB**; Run **12.24 ms** | M1, macOS 27.2.1 | 2 warmups, 5 samples | `awl-vs-swift-6.4.json` | **-76.5% compile, -64.1% RSS, -11.9% run** | Checked overflow enabled in both |
| `07_appkit_minimal` Debug | Compile 402.1 ms, 184.5 MB; Run **9.02 ms** | Compile **120.9 ms, 94.5 MB**; Run 9.69 ms | M1, macOS 27.2.1 | 2 warmups, 5 samples | `awl-vs-swift-6.4.json` | **-69.9% compile, -48.8% RSS**; Run +7.4% (Swift faster) | Awl uses explicit `extern` declarations, not full AppKit module graph yet |
| `07_appkit_minimal` Release | Compile 423.1 ms, 182.9 MB; Run 10.21 ms | Compile **124.4 ms, 94.5 MB**; Run **7.14 ms** | M1, macOS 27.2.1 | 2 warmups, 5 samples | `awl-vs-swift-6.4.json` | **-70.6% compile, -48.3% RSS, -30.1% run** | Same caveat on full AppKit SDK module import |
| 16-term expression typecheck | 2,694.7 ms / 71.9 MB RSS (custom overloaded `+`) | **18.3 ms / 21.4 MB RSS** (local non-overloaded `+`) | M1, macOS 27.2.1 | 2 warmups, 5 samples | `awl-vs-swift-6.4.json` | **-99.3% time** | Non-identical surface feature: Awl rejects ambiguous ad-hoc operator overloads by design |
| 20-file incremental rebuild | 471.0 ms clean / 215.6 ms leaf / 539.7 ms shared | Not started | M1, macOS 27.2.1 | Pending Awl multi-module driver | `swift-6.4-baseline.json` | Pending | Multi-module incremental build DAG not yet implemented |
| ARC class list traversal (`05_arc_objects`) Debug | Compile 248.0 ms, 80.5 MB, 54.6 KB; Run 99.25 ms | Compile **61.6 ms, 33.2 MB, 34.5 KB**; Run **88.56 ms** | M1, macOS 27.2.1 | 2 warmups, 5 samples | `awl-vs-swift-6.4.json` | **-75.2% compile, -58.7% RSS, -36.8% size, -10.8% run** | Unoptimized Awl ARC lowering + debug atomic counters active |
| ARC class list traversal (`05_arc_objects`) Release | Compile 318.7 ms, 90.9 MB, 52.6 KB; Run **57.49 ms** | Compile **67.8 ms, 40.5 MB, 34.4 KB**; Run 82.24 ms | M1, macOS 27.2.1 | 2 warmups, 5 samples | `awl-vs-swift-6.4.json` | **-78.7% compile, -55.4% RSS, -34.6% size**; Run +43.1% (Swift faster) | Awl has no ARC contraction/borrow-propagation pass yet and increments global debug counters in release runtime |
