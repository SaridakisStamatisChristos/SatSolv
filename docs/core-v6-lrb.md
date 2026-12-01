# Core v6 — conflict participation learning-rate branching

Opt-in `--experimental-lrb`, independent sibling of symmetry. Native C++ single-thread, no external solver. Inspired by Liang et al., Learning Rate Based Branching Heuristic for SAT Solvers (SAT 2016). This is an explicitly scoped participation-rate variant, not a byte-for-byte reproduction of MapleSAT.

A variable's assignment begins with its conflict timestamp. Each conflict in which it participates in analysis contributes at most one reward count. On unassignment with positive exposure, update Q <- Q + alpha*(participation/exposure-Q), alpha starts 0.4 and declines by 1e-6/conflict to 0.06. A zero-exposure temporary assignment cannot change the score. Scores are bounded in [0,1], startup occurrence order uses a prior <=0.05. LRB uses the existing exact indexed heap; no change to propagation, conflict resolution, backtrack level, proof logging, default heuristics or result contract. Clause-activity decay remains independent. Deterministic seed and reuse invariants tested.

Gate: exact reward arithmetic and saturation, repeated solver use, independent original model/DRAT checks on brute-force small cases and searched PHP, fixed all-30 diagnostic, then 60-second full qualification and external holdout before adoption. No SOTA claim.
