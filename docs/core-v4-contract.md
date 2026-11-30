# Core v4 — initial repair and controlled experiments

Parent: 2f870fa33b12a596e680d297b5ee9fa70153455b (generalized BVA branch). Historical branches and frozen benchmark remain unchanged.

## Requirements and acceptance
- R1 atomic cancellation: every returned BVA formula and emitted proof sequence is a committed prefix; native multi-round interruption regression.
- R2 exact core optimization: direction-selecting indexed heap updates and partial clause selection preserve total ordering, selected deletions, proof deletion order, and deterministic conflict/decision/propagation trajectory; reference heap and deletion/compaction tests.
- R3 multi-center BVA: all center/tail products must exist before a rewrite; no complementary centers; proof additions pivot-first; existential model projection; existing work/size limits; exhaustive rectangle test and external DRAT checks.
- R4 performance: preserve frozen 30, 60s/4GiB/300s proof contract. No feature adoption without certified paired non-regression and independent holdout; SOTA additionally requires current strong comparators and broader statistically credible evidence.

Both performance arms are opt-in. The legacy defaults are untouched apart from the cancellation repair. No claim is made from the presence of code or green diagnostic CI. Initial state: implementation submitted, execution/benchmark evidence pending. No merge into main until separately reviewed and accepted.

## Next stages
Measure phase-specific work/time; improve structural indexing and recurring inprocessing at safe root checkpoints; independently qualify search policy interactions. Do not mix unqualified features or revive rejected branches without a new causal premise.
