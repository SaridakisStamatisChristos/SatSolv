# M3 — Hybrid consolidation and independent audit

Status: PARTIAL; new CI evidence required before M4. Baseline main 46b7be130a4138c814d290eb9054b7ad18541984, qualified source 8476d2baf91d91453fe59bdfaf6a74df6fee29dd, identical tree 7720f004ecb283f4f875ec76e48630432ed487d4. PR #64 merged; post-merge CI 49162681579 completed successfully (3 jobs). Existing qualification head f4025f2b4dc0641f9841fa95474dfd77c3d85a62 reconciled in merge 62007883fa1a4e8d368688da24b22eb3a3ec019c with 19 disjoint qualification paths preserved. Neither history rewritten.

## Gates

- VERIFIED: merged source identity, original ordinary CI, branch reconciliation (no overlapping changes relative to common ancestor 32170ca5d990bd43468564a710b2d10b04a85203).
- PARTIAL: source inspection of Compact parsing, unsigned watch/index bounds, conflict analysis, proof addition before GC deletion, locked-reason remapping and proof budget handling; debug reconstruction checks added after collection.
- UNVERIFIED: new ordinary CI Compact/Hybrid regression and ASan/UBSan results, broad independent audit of Hybrid and overflow/IO edge cases, proof completeness on new runs.
- Prior certification numbers remain historical evidence, not newly reproduced measurements.
- ASan diagnostic runs omit RLIMIT_AS because shadow-memory reservation is incompatible with a 4 GiB virtual-address cap; ordinary release regressions retain the cap. This exception is not a competition run and cannot qualify performance.
- No reserved final instances accessed, no M4-M10 experiments executed, no changes to main, no release.

## Reproduce

Build Release and Debug with CMake; for Debug add -DSATSOLV_ENABLE_SANITIZERS=ON. Build external DRAT and LRAT checkers from marijnheule/drat-trim at 2e3b2dc0ecf938addbd779d42877b6ed69d9a985. See .github/workflows/ci.yml for exact commands. Run tools/x_compact_check.py and tools/x_hybrid_check.py against each binary; pass --sanitizer only to the instrumented build. Outputs and counterexamples are CI artifacts.

## Next executable action

Find the CI run for the commit introducing this document, inspect every job and artifact, repair any failure with a concrete reproducer, then close outstanding M3 audit gates before M4. Do not retry unchanged failures. The 60 s / 4 GiB / 2 GiB / 300 s competitive contract remains frozen. Do not access final holdout until M9 pre-registration.