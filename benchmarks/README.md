# Awl Benchmarks

Reproducible comparative workloads measuring Apple Swift baselines and Awl
implementations on identical hardware, macOS version, SDK, architecture, and
optimization settings (Sections 38 and 39).

## Running the Swift 6.4 Baseline

```bash
python3 benchmarks/run-swift-baseline.py
```

Raw measurements are written to `benchmarks/results/swift-6.4-baseline.json`.

## Methodology

- Host: Apple M1 (8 cores, 8 GiB RAM), macOS 27.2.1 (`arm64`), Xcode 27.0 (`MacOSX27.0.sdk`)
- Reference compiler: `Apple Swift version 6.4 (swiftlang-6.4.0.23.5 clang-2100.3.23.3)`
- Policy: 2 warm-up iterations discarded, 5 timed samples per configuration (3 samples for full multi-file clean/API-cascade builds), wall-clock via `time.perf_counter()`, peak RSS via `/usr/bin/time -l`, ARC call sites via `otool -tV`.

## Key Measured Swift 6.4 Baselines

| Workload | Mode | Compile Median (ms) | Peak RSS (MB) | Binary Size (B) | Runtime Median (ms) | Notable Call Sites |
|---|---|---:|---:|---:|---:|---|
| Empty `-typecheck` | N/A | 137.5 | 42.6 | N/A | N/A | Pure startup/stdlib floor |
| `01_minimal.swift` | `-Onone` / `-O` | 290.2 / 321.1 | 77.3 / 84.9 | 52,192 / 33,888 | 6.10 / 6.29 | 0 ARC |
| `02_arith_loop.swift` | `-Onone` / `-O` | 310.7 / 305.0 | 109.8 / 114.8 | 35,856 / 34,992 | 28.44 / 12.72 | 2-3 bridge releases |
| `04_generics_existentials.swift` | `-Onone` / `-O` | 226.4 / 330.8 | 79.3 / 99.0 | 56,304 / 54,168 | 309.98 / 14.45 | 21.5x debug penalty |
| `05_arc_objects.swift` | `-Onone` / `-O` | 238.6 / 305.0 | 80.3 / 90.9 | 54,600 / 52,560 | 99.42 / 56.94 | 13/12 (`-Onone`), 5/6 (`-O`) retain/release |
| `07_appkit_minimal.swift` | `-Onone` / `-O` | 385.8 / 390.8 | 184.9 / 184.1 | 53,080 / 52,368 | 9.37 / 7.03 | +107 MB RSS for `import AppKit` |
| 20-file clean vs leaf edit vs shared struct edit | `-Onone` | 471.0 / 215.6 / 539.7 | N/A | N/A | N/A | Shared edit slower than clean |
| Custom `+` overload chain (`N=4..16`) | `-typecheck` | 149.4 -> 2,587.9 | 59.1 -> 71.8 | N/A | N/A | Exponential growth persists in Swift 6.4 |
| Homogeneous `(a ?? i)` chain (`N=4..16`) | `-typecheck` | 144.2 -> 147.6 | 56.1 -> 56.8 | N/A | N/A | Already mitigated in Swift 6.4 |
