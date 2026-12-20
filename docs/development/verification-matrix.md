# Verification Matrix

Records formally checked properties, proof obligations, trusted assumptions,
and exact verification boundaries (Section 13 & Section 56).

No property is marked `Verified` until the proof checker executes against
positive and intentionally false test cases and rejects every false proposition.

| Property | Formal Semantics | Proof Obligation | Proof Checker | Trusted Assumptions | Verification Boundary | Result | Known Limitations |
|---|---|---|---|---|---|---|---|
| Function preconditions (`requires`) | Awl IR contract semantics (planned) | Caller proves precondition at call site | Independent C++ Awl verifier (planned) | Awl frontend -> IR lowering, LLVM backend, CPU/OS | Source/Awl IR only; LLVM IR -> machine code unverified | Not started | Pending Milestone 5 |
| Function postconditions (`ensures`) | Awl IR contract semantics (planned) | Callee proves postcondition on all return paths | Independent C++ Awl verifier (planned) | Same as above | Source/Awl IR only | Not started | Pending Milestone 5 |
| Checked integer arithmetic / division by zero | Bit-vector / bounded integer semantics (planned) | Divisor != 0 and no overflow | Independent C++ Awl verifier (planned) | Same as above | Source/Awl IR only | Not started | Pending Milestone 5 |
| Array/slice bounds safety | Index < length obligation (planned) | Bounds condition discharged statically or guarded | Independent C++ Awl verifier (planned) | Same as above | Source/Awl IR only | Not started | Pending Milestone 5 |
| Loop invariants & termination | Inductive invariant + well-founded measure (planned) | Base case, step, decreasing measure >= 0 | Independent C++ Awl verifier (planned) | Same as above | Source/Awl IR only | Not started | Pending Milestone 5 |
| Ownership & definite initialization | Awl IR ownership dataflow (planned) | No use-after-move, no double-drop, no conflicting mut borrow | Awl ownership analyzer (planned) | Safe subset excludes `unsafe` blocks and foreign callees | Awl IR | Not started | Does not rule out reference cycles |
| Foreign (C / Objective-C / AppKit) calls | Axiomatic trust boundary | Caller satisfies declared boundary annotations | Boundary checker only | External frameworks are unverified foreign binaries | Stops at FFI call edge | Not started | Verifying caller never proves AppKit/UIKit |
