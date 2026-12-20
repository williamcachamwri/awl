# Commit Accounting

Baseline revision: `b643c08f9b8c1bd1d9c324833619edc9bc040837` (initial Awl
repository commit).

## Counting Rules

1. Count only original Awl development commits reachable from `HEAD` starting
   at the baseline revision.
2. Exclude any commit carrying an `Imported-From:` trailer (upstream or
   third-party history).
3. Exclude empty commits.
4. Exclude commits that violate `scripts/check-commits`.
5. Automated counts never prove engineering substance by themselves; review
   history periodically for artificial splitting or churn.

## Audit Command

Run `scripts/audit-history` (or `scripts/audit-history --json`) to inspect the
live count, type distribution, violations, and remaining distance to the
1,000-commit maturity target.
