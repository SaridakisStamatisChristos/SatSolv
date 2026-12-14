# SatSolv-X Omega — continuation v1.0

Authority: user master directive, 2026-12-15. Continue on research/satsolv-x-qualification; never merge main or promote a configuration without evidence and authorization. This commit contains A1 partial implementation, not a new qualified solver.

## Recovered evidence
Base fe3b3f2bc570c97c47a649a9da055054f3d5f14c; tree 4813d6903f5aa6fd3b9af8a326a57ab64afabfe9. Run 49405359917 / artifact 16814923875, SHA256 cad2f41b4e04077ac5fb6b7b434288d75b00106db01441de1ed3c51b19523f7c (reported and matched by the performance-gate download log). Aggregate: 410 certified; 76 paired observations; Hybrid 20/38 PAR2 61.967083399631576; Modern Linear 17/38 PAR2 69.38080638492104; qualification false. Losses: combined-crypto1-wff-seed-101-wffvars-500-cryptocplx-31-overlap-2.cnf, vmpc_28.shuffled-as.sat05-1957.cnf, PRP_30_35.cnf, stb_792_333.apx_1_DS-ST.cnf. Gain: brent_69_0.05.cnf. Both lanes retained; union 21/38 is not a solver. No errors, contradictions or RSS violations reported. No obsolete solvers rebuilt.

The competition manifest has 400 unique GBD and ISO hashes, 67 exposed / 115 train / 51 validation / 167 final. Training, validation, final families pairwise disjoint; exposed/final family overlap zero. The 38 historical/pilot suite is a separate scope. No final CNF accessed; do not use final identities in policy.

## A1 experiment OMEGA-A1-001
Hypothesis: opt-in exclusive compact phase attribution and work counters are observable without changing untimed deterministic search semantics. Control and candidate are one binary, same seed 1, same route, profile off/on; alternate order. Generated chain, small SAT/UNSAT, pigeonhole and empty formulas. Falsify with independently verified original model or DRAT, exact model/proof and search-counter equality, disabled-profile zeros, exclusive time accounting, watch and binary activity, normal build on Linux and Windows. CPU time is child user+system time, wall phase time is not CPU time. No performance promotion based on this experiment. Instrumentation changes deadline overhead; timed runs need independent matched overhead measurements. Process-level CPU counters do not attribute individual phases. Compact blocker counts mean the current other watched literal is true, not a stored blocking-literal cache hit. General and compact counter semantics must be aligned before cross-lane throughput comparisons.

## Decisions and obligations
Keep Hybrid default and all modernization features. Reuse existing general phase instrumentation. Add missing Compact phase coverage without enabling it by default. Compile-time off specialization for per-watch counters. Do not infer cache misses from watch visits. Focused test is generated-only; ordinary CI may also run on this branch. Local checkout is blocked by DNS; native verification must be observed via CI. No claimed experiment result until the exact commit's workflow completes. Next: read focused results and repair any failures, then representative training profiling (hardware PMU access may be unavailable; report as such), followed by A2 packed watches/binary propagation and A3/A4. A5 full qualification after kernel changes. All A-J gates tracked in acceptance.json.

## Research anchors (verified primary sources)
- SAT 2026 proceedings/results: https://satcompetition.github.io/2026/
- Iterative symmetry: https://doi.org/10.4230/LIPIcs.SAT.2026.4
- CaDiCaL 3.0: https://doi.org/10.4230/LIPIcs.SAT.2026.40
- Extended resolution: https://doi.org/10.4230/LIPIcs.SAT.2026.28
- Algebraic solver: https://github.com/msoos/cryptominisat
- Proof formats: https://satcompetition.github.io/2026/output.html and https://veripb.org/

## Immutable promotion contract
60 s solver / 4 GiB AS / 2 GiB output / 300 s independent verification. Matched CPU and original CNF, pinned binary/checker, no required or paired verified losses/errors/contradictions/resource violations, suite PAR2 regression at most 3%, and at least one new verified solve or at least 5% combined weighted PAR2 improvement. Training for experiments, validation for selection, 167 protected final only after freeze. No SOTA claim from exposed coverage. Sequential and parallel results separate.

## A1 repair record OMEGA-A1-001-R1
Focused run 49422213723 diagnostic failed to compile: new phase_ member collided with existing saved-polarity phase_ vector. Rename only profiler member; no search or acceptance changes. Inspection also found Hybrid may emit LRAT, so use existing strict native proof-format dispatch and both pinned checkers, and exercise forced Compact GC. The previously automatic integrated modernization selection workflow was also triggered by the initial source commit (49422213539); retain its implementation but make its trigger manual to avoid rerunning a completed comparison on every Omega kernel edit. Ordinary CI and the focused diagnostic remain enabled. New native results pending.
