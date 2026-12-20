# Security Policy

Awl treats its compiler, IR verifier, proof checker, SDK importer, runtime,
build system, and CI/CD workflows as security-sensitive infrastructure.

## Supported Scope

Only implemented and tested subsystems recorded in
`docs/development/implementation-matrix.md` carry security guarantees.
Unimplemented or experimental components must not be used on untrusted inputs.

## Threat Model

See `docs/audit/security-model.md` and `docs/security/security-matrix.md` for
the full attack surface inventory, trust boundaries, mitigations, and known
risks.

## Reporting Vulnerabilities

Do not open public issues for unpatched compiler memory corruption, verification
bypasses, or supply-chain findings. Report privately with a minimal `.awl` or
binary reproduction, compiler revision (`awlc --version`), host architecture,
and observed crash or soundness failure.
