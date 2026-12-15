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

## A1 R1 observed evidence
Commit b4d71d2e45e678c465c5a934f7d1bb7efc12ecae; focused workflow 49422380352: Linux and Windows success; native CTest 10/10, paired instrumentation 16/16 (32 native executions). Artifact 16824727757 SHA256 c4a01db7e76b32a4c719e9c6e887c490f1cf3eff76285195fa34ef51c8bb7521 (runner upload log). No performance claim. Ordinary CI differential passed; remaining jobs not yet observed at this checkpoint.

## OMEGA-A1-002 training attribution
Preregistered six distinct training families absent from earlier pilot training families; manifest order only, no outcomes used. Exact selection in benchmarks/omega-a1-training.json. One current binary, one logical CPU per pair, alternating profile off/on twice, seed 1, equal internal 8s and outer 20s diagnostic wall limits; existing 4 GiB AS, 2 GiB file cap, 300s independent checks. Source and CNF SHA256 recorded at resolution before solving and same bytes checked for every arm. CPU seconds from wait4 measured separately from wall-clock phase timing. Retain all errors/timeouts; report equal-counter verified overhead descriptively only; no promotion and no protected inputs. PMU/allocator counts not yet measured. No solver code change in this experiment commit.

## A1 training evidence recovered
Run 49422964954 all six shards and aggregate passed. Summary artifact 16823094527, SHA256 04922ad73bf4c250f134df161a718dba69981d89674124d4e51744da1b1aa3a4 (upload log). 24/24 UNKNOWN, zero errors, no verified equal-work pair and no median ratio; no solve gain. Families count, multiplier-circuit-miters, exam-scheduling, allowable-seqence, boxfolding, cryptography. Ordinary CI 49422380178 and 49422964836 both all green. Add separate preprocessing/local-search/reserve attribution to existing exclusive timer schema (allocation covers instrumented reserve sites, not total allocator activity). Prior training evidence recovered from artifact by CI without solver reruns.

## OMEGA-A2-001 — exact compact opposite-watch cache
Hypothesis: skip descriptor/literal-arena loads when current opposite watch is true or binary propagation applies. Optional 32-bit sidecar per watch; high bit encodes binary, remaining bits encode exact opposite literal index. No new routing or default activation. Cache must equal opposite watched literal for live clauses; update sibling immediately after watched-literal swap; reconstruct from retained arena at GC. Binary uses original reason id and original watch order. No memory-budget claims: sidecar adds 8 bytes per reserved clause plus capacity slack; reported explicitly, must be assessed under 4 GiB cap. Falsify with exact proof, model and core-counter equality on exhaustive two-variable subsets, random formulas, chain, forced GC, proof ceiling, sanitizer/debug invariants. Test candidate off/on same binary; no performance promotion. Hardware counters, broad allocator coverage and matched throughput evidence still open. No holdout access.
