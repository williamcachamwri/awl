# Swift Compiler Pipeline and Package Build Audit

- Repositories: `swiftlang/swift` (`d828c4d4`), `swiftlang/swift-package-manager` (`715a52ca`)
- Inspected files: `swift-package-manager/Sources/PackageGraph/{PubGrub/PubGrubDependencyResolver.swift,ModulesGraph.swift,ModuleAliasTracker.swift}`, `Sources/Build/{BuildPlan/BuildPlan.swift,BuildOperation.swift,BuildManifest/LLBuildManifestBuilder*.swift}`, `swift/lib/ClangImporter/ClangModuleDependencyScanner.cpp`.

## Identified Weaknesses

1. **Flat global module namespace**: Colliding module names across dependencies require 1,138 LOC of rewriting in `ModuleAliasTracker.swift`, and `PubGrubDependencyResolver.swift:407-412` rejects two products of the same package at different versions.
2. **Multi-layer build orchestration overhead**: `SwiftPM` -> `BuildPlan` (1,429 LOC) -> `SwiftDriver` -> `LLBuildManifest` YAML -> `llbuild` creates redundant manifest generation, dependency scanning, and cyclic-manifest edge cases (`LLBuildManifestBuilder+Swift.swift:52-131`).
3. **High incremental leaf-edit floor & shared-struct invalidation cascade**: Measured on Apple Swift 6.4 (`benchmarks/results/swift-6.4-baseline.json`) for a 20-file module (`-Onone`): clean build **471.0 ms**, single leaf body edit **215.6 ms** (46% of clean), shared public struct edit **539.7 ms** (15% slower than clean).
4. **Fragile Clang scanner flag coupling**: `ClangModuleDependencyScanner.cpp:50-160` drops `-fmodule-format=` via hacks and round-trips a full `clang::CompilerInvocation` to avoid PCH optimization mismatches.

## Existing Mitigations

- PubGrub conflict-driven resolver with diagnostic explanations (`PubGrubDependencyResolver.swift:310-321`) and manifest caching (`cacheBuildManifest`, `LLBuildManifestBuilder.swift:136-140`).

## Awl Design Decisions

- Package-scoped module namespaces from day one.
- Single unified incremental build DAG inside `awl` with interface-hash invalidation (body edits never invalidate downstream callers unless public ABI/inlinable interface hash changes).
- Fast C++20 compiler startup (< 15 ms target vs Swift 6.4's 137.5 ms empty `-typecheck` floor).
