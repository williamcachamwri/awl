# Commit Policy

Every original Awl commit must use Conventional Commits without scopes.

## Format

```text
<type>: <lowercase imperative description>
```

Breaking changes:

```text
<type>!: <lowercase imperative description>

...

BREAKING CHANGE: <concrete description of the break>
```

Allowed types: `feat`, `fix`, `perf`, `refactor`, `test`, `docs`, `build`,
`ci`, `chore`, `revert`.

## Prohibited Patterns

- Scopes (`feat(parser): ...`, `fix(runtime): ...`) are rejected.
- Trailing periods in subjects are rejected.
- Empty commits are rejected.
- Placeholder subjects (`wip`, `misc changes`, `temp`) are rejected.
- Fabricated co-authors or AI-attribution trailers are rejected.
- Subjects over 72 characters are rejected.

## Validation

Run `scripts/check-commits` locally before pushing. CI runs the same script
independently on every push and pull request.
