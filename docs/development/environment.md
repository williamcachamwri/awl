# Development Environment Discovery

Recorded from live host probing before compiler implementation (Section 04).

## Host Hardware and OS

- Machine: Apple M1 (`arm64`, `T8103`)
- CPU cores: 8
- Memory: 8 GiB (`8,589,934,592` bytes)
- Operating system: macOS 27.2.1 (Build `26B131`, Darwin `27.2.0`)
- Disk free space at start: 936.8 MB (blocker resolved by user-approved
  cleanup of unrelated directories; 39.6 GB free before LLVM install)

## Installed Apple Toolchain and SDKs

- Active developer dir: `/Applications/Xcode-beta.app/Contents/Developer`
- Xcode: 27.0 (`27A5209h`)
- Apple Clang: `21.0.0` (`clang-2100.3.23.3`, target `arm64-apple-darwin27.2.0`)
- Apple Swift: `6.4` (`swiftlang-6.4.0.23.5 clang-2100.3.23.3`, target `arm64-apple-macosx27.2.0`)
- macOS SDK: `MacOSX27.0.sdk`
- iOS SDK: `iPhoneOS27.0.sdk`
- iOS Simulator SDK: `iPhoneSimulator27.0.sdk`
- Additional SDKs present: DriverKit 27.0, tvOS 27.0, visionOS 27.0, watchOS 27.0

## Build, Debug, and Inspection Tools

- CMake: `4.3.4` (`/opt/homebrew/bin/cmake`)
- Ninja: `1.13.2` (`/opt/homebrew/bin/ninja`)
- Git: `2.54.0` (`Apple Git-157`)
- LLDB: `/usr/bin/lldb`
- Binary / profiling tools: `otool`, `nm`, `lipo`, `codesign`, `dwarfdump`,
  `xctrace`, `sample`, `leaks`
- GitHub CLI: `/opt/homebrew/bin/gh` (authenticated as `williamcachamwri`)

## Sanitizer and Fuzzing Support

Probed with live compile-and-run checks against Apple Clang 21.0.0:

- `-fsanitize=address,undefined`: Supported and verified at runtime.
- `-fsanitize=thread`: Supported and verified at runtime.
- `-fsanitize=fuzzer` (Apple Clang): Unsupported (`libclang_rt.fuzzer_osx.a`
  is absent from Xcode toolchain). Requires Homebrew LLVM for libFuzzer.

## Signing and Simulators

- Code signing identities: 3 Apple Development identities present in keychain;
  no Developer ID Application / Installer notarization credentials verified.
- Simulator devices: `xcrun simctl list devices available` returned no ready
  devices (`iOS 18.0` disk image reported `Malformed bundle`); iOS Simulator
  runtime execution is blocked until a valid runtime/device is provisioned.
- iOS physical device execution: Blocked (no attached physical device verified).

## LLVM Toolchain Status

- Installed via Homebrew bottle: LLVM `23.1.7` (`/opt/homebrew/opt/llvm`,
  `/opt/homebrew/Cellar/llvm/23.1.7_1`), license `Apache-2.0 WITH LLVM-exception`.
- Shared library: `/opt/homebrew/opt/llvm/lib/libLLVM.dylib` (`libLLVM.23.1.dylib`),
  targets include `AArch64` and `X86`.
- Clang C API: `/opt/homebrew/opt/llvm/lib/libclang.dylib` (41 MB).
- Companion tools verified present: `FileCheck`, `clang-format`, `clang-tidy`.
- Fuzzing verified live: `/opt/homebrew/opt/llvm/bin/clang++ -fsanitize=fuzzer,address`
  compiles and executes cleanly against `MacOSX27.0.sdk`.
- Remaining disk space after install: 34 GiB free on `/System/Volumes/Data`.

## Repository State

- Repository root: `/Users/wica/.gemini/antigravity/scratch/awl`
- Branch: `main`
- Baseline commit: `b643c08f9b8c1bd1d9c324833619edc9bc040837`
- Git identity: `williamcachamwri <2741582+williamcachamwri@users.noreply.github.com>`
