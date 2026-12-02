# Core v17 — bounded SAT-only warm-start rescue

Parent: qualified v15 on main (2e1b9eb835391067e8424792fcecdcbe0152aa1b); v16 was a correctly certified negative performance experiment (run 46934503715), not an ancestor.

## Mechanism
A single opt-in original-CNF local-search lane is triggered at 1M conflicts or 75% of the shared wall-clock budget, whichever occurs first. It receives a copy-free read-only view of CDCL saved phases, independently normalizes clauses, propagates original units, indexes occurrences, and uses focused weighted make/break search with deterministic random ties, plateau noise and capped clause weights. No filename, family, expected answer, or benchmark metadata enters this lane. It cannot emit UNSAT. On exhaustion or interruption it discards all local state and resumes the exact existing CDCL trajectory (except consumed wall time). A successful assignment is checked against every original, unnormalized clause before acceptance; original-space model restoration is bypassed only for that checked witness. The existing proof stream is finalized normally.

Limits: 1M variables, 2M raw clauses, 8M raw literals, max raw width 4096, 250M charged visits (configurable; zero disables exactly), up to 12 seconds or 20% of original deadline, whichever is smaller, and existing overall deadline. Interruption is polled every 4096 charged operations and before committing a witness. No parallel resource multiplier or new dependency. Incomplete by design; no general speed/completeness claim. Failed rescue can cost time, so retention of the precise v15 roster is mandatory.

## Evidence contract
- Native unit tests: unit chains, duplicate/tautological rows, conflicting units, invalid literals, empty formula/clause, non-unit UNSAT, cancellation, work bounds and deterministic replay on 1,200 small exhaustive-truth comparisons.
- CLI: 84 observations over 28 independent small cases, original-CNF model validation, external DRAT verification, exact zero-budget trajectory, and nonzero unsuccessful lane proof/model/trajectory identity on 12 non-unit UNSAT cases.
- Unchanged v15 sparse Hall certification, native correctness, sanitizer and differential suites.
- Current-only candidate vs pinned Kissat; identical frozen 30 cases, 60s / 4GiB / 300s checker. Retain all 14 original solves and gain at least one; no relaxation. Historical PAR-2 is unpaired. No old version performance reruns.
- Native certification and actual competitive gain remain unverified until workflow execution. No default changes.

Prior mechanism: focused stochastic local search / weighted WalkSAT, not asserted novel. Distinct from v16 structural UNSAT detection.
