# Swift Type System and Constraint Solver Audit

- Repositories: `swiftlang/swift` (`d828c4d4`), `swiftlang/swift-evolution` (`3c838486`)
- Inspected files: `lib/Sema/{CSSolver.cpp,ConstraintSystem.cpp,TypeCheckConstraints.cpp,CSApply.cpp}`, `proposals/{0377,0390,0413}.md`.

## Identified Weaknesses

1. **Exponential bidirectional constraint solving (`CSSolver.cpp`, `ConstraintSystem.cpp`)**:
   - Every overload set (`addOverloadSet`, `ConstraintSystem.cpp:1234-1265`) and IUO/dynamic-lookup unwrap (`buildDisjunctionForOptionalVsUnderlying`, L1501-1556) creates a `ConstraintKind::Disjunction` skipped by `simplify()` (`CSSolver.cpp:491-493`) and searched via LIFO backtracking (`SolverScope` + `SolverTrail::undo`, L680-730, L1026-1096).
   - Live reproduction on Apple Swift 6.4 (`benchmarks/results/swift-6.4-baseline.json`): a 5-overload custom `+` operator with unannotated `1` literals (`Vec(x: 1, y: 2) + 1 + ...`) scales from **149.4 ms** (`N=4`) to **2,587.9 ms** (`N=16`).
   - Narrow optimization: `tryOptimizeGenericDisjunction` (`CSSolver.cpp:1161-1267`, `// Performance hack:`) handles only **2** generic choices with no `Any`, `Optional`, or numeric literals.
2. **Double-solve on errors & heavy solution copying**:
   - Failed/ambiguous expressions invoke `salvage()` (`ConstraintSystem.cpp:2081-2170`), re-solving from scratch with `recordFixes = true`.
   - `finalize()` (`CSSolver.cpp:57-270`) copies ~25 maps per candidate `Solution`; `typeCheckTarget` (`TypeCheckConstraints.cpp:314-316`) still runs `replaySolution` (`// FIXME: This shouldn't be necessary`).
3. **10,119 LOC post-solve AST rewriter (`CSApply.cpp`)**: Implicit coercions, bridging, existential boxing, and result builders require a giant second AST rewrite pass.
4. **Retrofitted ownership & typed-throws friction (`SE-0390`, `SE-0377`, `SE-0413`)**:
   - Retrofitting `~Copyable` required suppressed-constraint syntax, broke ABI when toggling `Copyable`, and initially excluded generics/Optionals/classes.
   - `SE-0413` pulled `FullTypedThrows` closure inference out of Swift 6.0 due to compatibility and solver complexity (`0413-typed-throws.md:15, 1134-1185`).

## Existing Mitigations in Audited Swift

- `isTooComplex()` (`ConstraintSystem.cpp:67-113`) caps solver memory, wall timeout, scopes, and trail steps; connected-component `SplitterStep` (`CSSolver.cpp:1028`), branch-and-bound pruning, and protocol-extension operator filtering (`ConstraintSystem.cpp:4037-4070`) already mitigate homogeneous `(a ?? literal)` chains (measured flat at ~146 ms in Swift 6.4).

## Awl Design Decisions

- Local bidirectional type checking (`specification/03-types.md`), immediate literal defaulting, exact label/arity filtering without cross-operator exponential disjunctions, explicit numeric conversions, first-class `noncopyable`, and typed `throws(E)` without legacy `rethrows`.
