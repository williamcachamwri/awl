# Swift Frontend and Parser Audit

- Repositories: `swiftlang/swift` (`d828c4d4`), `swiftlang/swift-syntax` (`6a7b5285`)
- Inspected files: `swift/lib/Parse/{ParseRequests.cpp,Parser.cpp}`, `swift-syntax/Sources/SwiftParser/{Parser.swift,Lookahead.swift,LoopProgressCondition.swift,IncrementalParseTransition.swift}`.

## Identified Weaknesses

1. **Dual-parser maintenance burden**: Swift maintains both C++ `lib/Parse` (29,596 LOC) and Swift `SwiftParser` (20,380 LOC). `shouldParseViaASTGen` (`ParseRequests.cpp:368-407`) still falls back to C++ `lib/Parse` for SIL, token collection (SourceKit), debugger support, IDE completion, and Clang attributes.
2. **Debug-mode stack depth sensitivity**: `SwiftParser/Parser.swift:148-152` clamps `defaultMaximumNestingLevel = 20` in DEBUG builds (256 in release) because Swift recursive-descent frames consume large stack space without optimization.
3. **Incremental arena retention**: Reused syntax subtrees keep prior `SyntaxArena` buffers alive until forced reparsing compacts them (`IncrementalParseTransition.swift:57-72`).
4. **Heavy backtracking**: C++ `lib/Parse/Parser.cpp` relies heavily on `BacktrackingScopeImpl` (`L208-215`) for ambiguous generic/closure/operator syntax.

## Existing Mitigations

- `StructureMarkerRAII` (`Parser.cpp:905-916`) cuts off lexing past `MaxDepth`.
- `SwiftParser` uses allocation-free `Lookahead`, `LoopProgressCondition` against infinite recovery loops, and `defaultCompactArenaThreshold = 64`.

## Awl Design Decisions

- Maintain **one** single C++20 parser from day one (recursive descent for declarations/statements + Pratt parser for fixed-precedence expressions), zero cross-module precedence tables, explicit depth limit (`256`), and flat arena AST storage shared by `awlc`, `awl-fmt`, and `awl-lsp`.
