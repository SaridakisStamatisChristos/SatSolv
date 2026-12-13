# SatSolv-X research campaign — initial implementation

Parent: exact v41 1e0d54d5cb8496b3df12dcc5ab7c331c454c5cd9. Historical v19, v22, v41, v42, v43 and all negative evidence stay intact. The original research screen did not authorize production promotion. The owner subsequently authorized consolidation as the active development baseline, without changing CLI defaults or claiming repeat qualification. See [active baseline](active-baseline.md).

## Evidence contract
- No false SAT/UNSAT. A local search may return only an independently checked original model; CDCL proof and reconstruction paths remain authoritative.
- Same 60 s / 4 GiB / 300 s independent proof checker / seed 1 for screening. The frozen 30 cases are development data, not independent SOTA evidence.
- Exact v22, exact v41 combined, same-binary disabled control, five singleton policies and pinned Kissat; 270 observations over six shards with rotated execution order. No combined performance arm until singleton evidence justifies one.
- Retain all 16 historical v19 solves, >=17 solves, strict paired Kissat numerical superiority, no losses against either historical control or current plain, and PAR2 no worse than all three. Eligible is not promoted; repeat and independent holdout gates follow.

## Implemented candidates
R1: retain provenance, per-instance counters and policy activity in paired summaries; investigate unresolved fixed-work mismatch from v41. Existing profile-core remains available. No diagnosis claim from counters alone.
R2: bounded dual-mode adaptive LBD restart controller with fixed-point short and long windows; switches only at root restart. Focused 64–1024 conflicts, stable bounded legacy Luby 512–8192.
R3: separate mode-dependent EVSIDS decay and saved/target phase policy. Not a claim of a new branching algorithm.
R4: private persistent original-CNF walker. Incremental clause counts and unsatisfied index survive at most eight work/time slices. All flips charged before mutation. No inference exported. Improving phase hints are copied only under the shared work cap and may guide future CDCL decisions. Original model scan before SAT. Existing rescue remains unchanged when disabled.
R5: learned-clause resolution activity density per literal/LBD cost; retain the locked/binary/glue exclusions and deletion count. Independent ablation.
R6: zero-yield split-probe backoff, preserving certified kernel, per-round budget and four-round ceiling. Independent ablation.
R7: existing certified parity/cardinality/Hall and congruence mechanisms retained; new cross-mechanism structural reasoning not implemented.
R8: no speculative layout rewrite. Profile and fixed-work attribution required before modifying memory representation.
R9: separate training and validation required; no tuning of validation results. Not implemented in this initial stage.
R10: current SAT Competition 2026 main-track external qualification required (including satsuma-iter+kissat, contemporary Kissat and CaDiCaL). Not yet executed. Current comparator is historical only.

## Prior art
- Cai et al., Deep Cooperation of CDCL and Local Search for SAT, IJCAI 2022, https://ijcai.org/proceedings/2022/734
- Not All Restarts Are Equal: MAB-Learning at the Right Time Scale for SAT, CP 2026, https://drops.dagstuhl.de/storage/00lipics/lipics-vol379-cp2026/html/LIPIcs.CP.2026.39/LIPIcs.CP.2026.39.html
- Official 2026 rules and updated results, https://satcompetition.github.io/2026/
These ideas are prior art, not novelty claims. Policy constants are experimental defaults, not fitted to the 30-case results.

## Verification
530 new CLI original-model/DRAT and zero-budget identity records, 400 new deterministic persistent-walk truth comparisons, controller state boundary tests and prior v41/standard certification. All passed in the completed singleton screen and standard CI. The separately pinned diagnostic branch also passed real activation and timeout tests. Performance screening is separate from certification. CI green is never a performance pass.
