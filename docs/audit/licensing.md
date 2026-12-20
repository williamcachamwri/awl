# Upstream Licensing Audit

Every upstream repository audited in Milestone 0 was verified directly from its
in-tree license file at the pinned revision (Section 05.11).

| Upstream Component | Pinned Commit | Verified License | Key Redistribution & Patent Obligations | Awl Usage Policy |
|---|---|---|---|---|
| `swiftlang/swift` | `d828c4d4` | `Apache-2.0 WITH Runtime-Library-Exception` (`LICENSE.txt`, sha256 `770af829...`) | Apache-2.0 notices + patent clause on compiler/tool source; Runtime Library Exception waives 4(a)/(b)/(d) for compiled binary runtime embeds | Research/audit reference only; zero Swift source copied into Awl |
| `swiftlang/swift-syntax` | `6a7b5285` | `Apache-2.0 WITH Runtime-Library-Exception` (`LICENSE.txt`) | Same as above | Research/audit reference only |
| `swiftlang/swift-evolution` | `3c838486` | `Apache-2.0 WITH Runtime-Library-Exception` (`LICENSE.txt`) | Same as above | Design specification reference only |
| `swiftlang/swift-package-manager` | `715a52ca` | `Apache-2.0 WITH Runtime-Library-Exception` (`LICENSE.txt`) | Same as above | Architecture reference only |
| `apple-oss-distributions/objc4` | `fb265098` | **APSL 2.0** (`APPLE_LICENSE`, L1-367) | File-level copyleft on Externally Deployed Modifications INCLUDING network/SaaS services (§1.4(b)); Exhibit A notices; automatic patent-litigation termination (§12.1(c)); GPL-incompatible | **NEVER copy, vendor, or adapt `objc4` source/headers into Awl.** Link dynamically to OS `/usr/lib/libobjc.A.dylib` only. |
| `anthropics/rattle` | `3237c149` | `Apache-2.0` (`LICENSE`, `NOTICE`, `antt/LICENSE`, `antt/NOTICE.md`) | Retain LICENSE + NOTICE if copying code; `antt/NOTICE.md` cites MIT/Apache-2.0/BSD-3 ports and explicitly notes LGPL/AGPL/CC-BY-SA items are ideas/references only, not copied code | Clean-room C++ architecture inspiration only; zero Rattle/AnTT/Rust code linked or copied |
| `llvm/llvm-project` & Homebrew LLVM `23.1.7` | `0cd4f3c7` / `23.1.7_1` | `Apache-2.0 WITH LLVM-exception` (`LICENSE.TXT:1-222`; legacy UIUC notice L236-278) | Bundle `LICENSE.TXT` with distributed Awl toolchains; LLVM Exception waives 4(a)/(b)/(d) for embedded object code and includes GPLv2 waiver | **Reused via dynamic linking** (`libLLVM.23.1.dylib`, `libclang.dylib`) |
| Apple SDKs (`MacOSX27.0.sdk`, `iPhoneOS27.0.sdk`, `iPhoneSimulator27.0.sdk`) | Xcode `27.0` (`27A5209h`) | Proprietary Apple Xcode / SDK Agreement | **Never redistribute Apple SDK headers, TBDs, or frameworks** | Discover locally at build time via `xcrun --show-sdk-path` only |
| Awl (Original Project) | `b643c08`+ | `Apache-2.0 WITH LLVM-exception` (`LICENSE`) | Compatible with LLVM 23.1.7 and user native application binaries | Original C++20/C17/ObjC++ code |
