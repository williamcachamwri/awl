// Reproduces Swift constraint-system disjunction behavior with overloaded
// numeric operators, nil-coalescing, and unannotated numeric literals.
func computeOverloaded(a: Int?, b: Int?, c: Int?, d: Int?) -> Int {
    let x = (a ?? 1) + (b ?? 2) + (c ?? 3) + (d ?? 4)
        + (a ?? 5) + (b ?? 6) + (c ?? 7) + (d ?? 8)
    return x
}

func computeDoubleChain(_ x: Double) -> Double {
    return (x + 1.0) * 2.0 - (x / 3.0) + (x * 4.0) - (x + 5.0) * (x - 6.0)
}

let r = computeOverloaded(a: 10, b: nil, c: 20, d: nil) + Int(computeDoubleChain(3.5))
if r == 0 {
    fatalError("unreachable")
}
