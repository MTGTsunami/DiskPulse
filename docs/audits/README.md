# Audit records

[Documentation](../README.md) · [Security model](../../SECURITY.md) · [Development history](../development-history.md)

Use the record for the build you are examining. Each report preserves the findings,
remediation, test scope, application write counts and executable fingerprint from
that review. A passing suite describes the cases exercised on that build.

| Record | Build | Main question | Full CTest per configuration |
| --- | --- | --- | ---: |
| [Phase 8](phase-8.md) | 0.8.0 | Does verification read back the same owned file and preserve evidence of a mismatch? | 41/41 |
| [Phase 7.2](phase-7.2.md) | 0.7.2 | Does the reader enforce range, pacing and stop conditions independently? | 32/32 |
| [Phase 7.1](phase-7.1.md) | 0.7.1 | What was requested, opened, verified and closed when access failed? | 31/31 |
| [Phase 7](phase-7.md) | 0.7.0 | How are raw reads restricted and unique byte coverage counted? | 30/30 |
| [Phase 6](phase-6.md) | 0.6.0 | Which NVMe queries are issued and how are untrusted responses parsed? | 24/24 |
| [Phase 5](phase-5.md) | 0.5.0 | How are benchmark writes, completion lifetimes and results bounded? | 19/19 |

## Reading the evidence

- Counts refer to the recorded full Debug and Release runs. Each report identifies
  any later changes and smaller follow-up runs. See [Building and testing](../building.md)
  for the current default suite and the separate opt-in tests.
- Write ledgers count application test data across the stated runs. Budgets, bytes
  submitted, completed transfers and physical storage wear measure different things.
- Mocked device calls exercise application behavior. The [Phase 7.3 observations](../development-history.md#phase-73)
  come from the owner's hardware runs and have a different scope.
- Historical paths under `build/` describe local evidence excluded from Git.
  File names such as `SCAN.md` refer to the layout at review time. Rebuilding can
  change an executable's SHA-256. Compare a digest only with its exact artifact.
- The audit archive begins at Phase 5. The [early validation records](../development-history.md#early-validation-records)
  summarize the reported Debug and Release results and test writes for Phases 1–4.
