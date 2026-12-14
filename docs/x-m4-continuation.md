# M4 — Exposed contemporary Hybrid replay

Candidate e1efdc597085fa5e368ca460ed2bb4aec31012df, source tree 3c3b0a19db496766c9fbea93d4d9abeb34f08a6b, ordinary CI 49165516275 green. Original pilot JSON, official archive identities, build/run scripts, dataset partition and historical artifacts remain unchanged. The new specification copies the exact eight source/decompressed hashes. Four train and four previously inspected validation inputs are EXPOSED DEVELOPMENT; neither is an independent holdout.

Nine arms (72 planned observations): native default, X, scheduler, Compact, Hybrid, official Kissat, CaDiCaL 3, AE-Kissat-HUCB, Satsuma-Lex-Kissat. All use 60 s wall, 4 GiB RLIMIT_AS per process, 2 GiB per-file ceiling, 300 s verification. Native seed 1; official submission defaults preserved, not falsely equated with native seed. Serial rotated comparisons within the same instance runner. Linux wait4 peak RSS is not aggregate simultaneous process-tree memory. Process groups are killed after wrapper exit or timeout. Outer workflow timeout is only an orchestration ceiling, not a larger solver budget.

Independent streaming SAT model checking and DRAT/LRAT/VeriPB verification. Pinned DRAT trivial UNSAT exit-one exception; native LRAT requires authorized route and telemetry. DPR/GRAT checker rejection is unresolved compatibility rather than timeout. Definitive output emitted before timeout is retained as a claim, never counted as ordinary timeout; it is ineligible unless independently verified and normal timely exit. Proof bytes and native UNKNOWN telemetry recorded before classification; stderr tail and hashes retained. Source pins and known-truth checks unchanged. Metrics are diagnostic unless certification passes. No promotion or SOTA authorization. Do not fetch any of the 167 final CNFs.

Next: inspect M4 workflow preflight, each split artifact and aggregate; diagnose actual errors before repeating a failed observation. M5 blocked until contemporary comparison evidence is reconciled. 


## Active execution checkpoint

M4 harness commit 5f64fe3160af82f30c1d63bb168b390a94f2b0f7; workflow https://github.com/SaridakisStamatisChristos/SatSolv/actions/runs/49171556678. Ordinary CI https://github.com/SaridakisStamatisChristos/SatSolv/actions/runs/49171556610. Both development split jobs started. Native candidate stays e1efdc597085fa5e368ca460ed2bb4aec31012df. Historical failed six-arm pilot 49152317238 is retained, with 48 attempted records and explicit invalid-status failures on train and validation. In particular its ECC X/scheduler failures were subsequently confirmed as allocation failures by the separate memory qualification; do not infer other comparator failures have the same cause. M4 captures bounded stderr and wait4 RSS for diagnosis.

Corrected the successor workflow's aggregate artifact path from development-summary.json to m4-summary.json before future executions. The already-running workflow uses its original definition, so its aggregate upload may warn that the old filename does not exist. Its aggregate metrics log and two full split artifacts remain the evidence sources; recover the summary from the same-run split results if necessary, without rerunning the expensive comparison solely for an upload typo. This documentation/workflow-only correction deliberately skips push CI to avoid duplicating the active pilot. It does not modify the executing harness or solver.

Current status: M4 RUNNING; no results accepted yet. Next inspect 49171556678's two split results, then the aggregate log. Reconcile resource failures and verification failures separately before M5.


## M4 observed results and owner-authorized gate separation

Run 49171556678 completed all 72 observations on eight exposed inputs. Original strict gate failed, six execution/resource errors, 21 eligible independently verified solves, 44 timeouts and one UNKNOWN. No independently verified truth contradiction reported. Ordinary CI 49171556610 passed all three jobs. Split artifacts 16701838054 (train, SHA256 4ee3841cd59c1de8acb2f7cba98ad77b49f8623d1d9128c0831d77ba56b23de8) and 16701781884 (validation, SHA256 301f097710f218cc15b2fd5733f99933778734a8d03e422370e39982ac4a8fd1). Aggregate log job 151276332528; missing upload filename defect already corrected. Original outcome remains RED under original policy.

| Arm | Solved | PAR2 s | Errors |
|---|---:|---:|---:|
| default | 2 | 93.9094 | 1 |
| X | 2 | 94.5841 | 1 |
| scheduler | 2 | 94.6209 | 1 |
| Compact | 2 | 91.9625 | 0 |
| Hybrid | 3 | 79.9594 | 0 |
| Kissat | 3 | 77.0935 | 0 |
| CaDiCaL 3 | 2 | 92.1391 | 1 |
| AE-Kissat-HUCB | 3 | 77.8483 | 0 |
| Satsuma-Lex-Kissat | 2 | 91.7234 | 2 |

Candidate solves both retained scheduler successes and ECC recovery. ECC Hybrid 3.8775 s, 884648 KiB; Kissat 7.6258 s, 1927300 KiB. Argumentation Hybrid 11.8068 s, 601376 KiB vs scheduler 11.7298 s, 3270784 KiB. Stable-semantics Hybrid UNSAT 23.9912 s, verification 8.8391 s, proof 205551995 bytes; Kissat UNSAT 6.5347 s, verifier 61.7647 s, proof 46420940 bytes. Graph Hybrid UNKNOWN at 56.5014 s, proof 2147483107 bytes; no false solve. Five instances unsolved by every arm. Satsuma graph proof reached exact 2GiB cap; other resource errors are Satsuma argumentation and native default/X/scheduler and CaDiCaL ECC. Train/validation CPU models differ; each instance comparison is within one runner. Old wait4 timeout RSS may miss descendants.

Owner directive 2026-12-14: competitor errors must not block native progress. Policy v2 separates candidate validity, baseline lanes, official outcomes and shared integrity. All 72 original observations and scores retained; no relabeling historical results, no new candidate tuning, no changes to solver budgets or external versions. Hybrid candidate gate requires all eight pinned inputs, all candidate records valid and definitive claims verified, no scheduler paired loss, no independently verified contradiction. Legacy native arms' errors remain reported and do not become candidate errors. Official build/smoke failure now records unavailable comparator arms without blocking native execution. Shared source integrity and verified contradictions remain hard gates. Missing competitor results block completeness claims, not intrinsic candidate validity. No claim of general SOTA or promotion. Sampled group RSS supplements wait4 prospectively; samples are lower bounds, include shared-page double counting, and do not impose an aggregate memory limit. Historical RSS unchanged.

Evidence-only reconciliation workflow downloads the original same-run split artifacts and recomputes policy v2 with exact original harness and candidate pins. No solver rerun or holdout access. M4 candidate evidence supports progression; final formal gate pending actual reconciliation execution. The expensive replay no longer triggers on routine harness changes; run it explicitly or on a new pilot specification. Next M5 investigate stable-semantics solver gap, graph proof-volume exhaustion, parsing and binary implication cost, using exposed inputs only. 


## M4 formal closure — PASS (candidate gate v2)

Reconciliation commit 9c5cf1b94c8a6fbdc32ace398927b8d8290a681b; workflow 49226647233, job 151440542486, completed SUCCESS. Policy suite 14 positive/negative scenarios and runner preflight PASS. Both original split artifact downloads passed, exact harness/native/row/resource pins validated; aggregate recomputation passed without any solver execution. Reconciled full-evidence artifact 16723131718, SHA256 0675541190832c1ff321ce4465ad4f36a6ee22f279c081392ee975ea99afd46d. Original run 49171556678 remains failed under policy v1; historical split gate booleans [false,false] explicitly preserved.

Gate v2 actual results: shared_integrity_passed=true, verified_contradictions=[], all_observations_present=true, native_qualification.candidate_passed=true, paired_scheduler_losses=[], Hybrid 8 observations, 3 verified definitive claims, 0 unverified claims, 0 errors, PAR2 79.95944263062498 s. Comparator gate separately reports all_comparator_records_valid=false (three external errors). Three legacy native resource errors remain documented per arm, not counted as Hybrid errors. No final inputs accessed, general_sota_established=false, promotion_authorized=false. Owner-authorized gate correction is retrospective and explicitly labeled; it cannot turn this exposed pilot into independent validation.

M4 CLOSED for native progression; M5 unlocked. Preserve exact M4 native candidate and evidence as baseline. No solver modification in this closure. Future experiments must not conflate intrinsic correctness with competitor resource failures. M5 priority: profile proof production near the 2GiB cap, stable-semantics search/verification split, bounded local walk, binary implication and memory locality on the exposed development set; paired native controls and all positive/negative outcomes. No final holdout until M9 pre-registration. M5 experiments have not started at this checkpoint.
