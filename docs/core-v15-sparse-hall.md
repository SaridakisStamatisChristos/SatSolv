# Core v15 — sparse ALO/AMO Hall witness discovery

Base: qualified v13 at 384d426129ca2212be91d4bcfe785f020e4690dc. v14's unqualified circuit extension is not inherited.

## Contract
Opt-in only. Existing v13 search and proof construction run first. The additional search greedily selects disjoint original ALO clauses, includes original unit ALOs, and groups their signed literals into columns only when every pair has an explicit original binary exclusion. The search tries three deterministic row orders and charges at most 3,000,000 additional discovery work units within the original shared parity budget. Failure to find a witness is not a satisfiability conclusion. A successful discovery must pass the existing raw-CNF witness verifier and unchanged extended-resolution LRAT construction. The original signed literal, original clause ID, variable disjointness and pairwise exclusion contracts are unchanged. No use of instance identity or expected truth.

For any selected row, its original ALO forces one or more cells true. Every column can contain at most one true cell. If an alternating matching closure contains k+1 rows and k columns, all row cells are confined to these columns, and assigning a true cell per row violates column capacity. Greedy discovery need not be complete. The certificate is constructed and checked independently; the combinatorial argument alone never produces a definitive answer.

## Acceptance
- Existing default, flags, v13 and historical proof/performance lanes unchanged.
- 128 independent original-CNF observations including 12 CakeML-replayed v15 LRAT refutations and 20 SAT fallbacks; signed renaming, duplicate/tautological clauses, missing exclusion and zero-budget identity.
- Same-binary frozen 30 comparison against v13 and pinned Kissat; 60 s solver / 4 GiB / 300 s checker. Candidate requires at least 14 solves, at least one gain, no losses and non-regressed PAR2. Preserve failure evidence, no automatic promotion.
- Candidate is not qualified until actual CI evidence exists. No general SOTA claim.

## Limits
Greedy row packing/column covering is incomplete; multiple covers may exist. Discovery time and proof size are bounded by existing work and certificate caps. Existing v13 recognition can consume the available budget before this pass. The original corpus was examined for failure attribution, not used as solver routing data. A successful frozen gate would still require separate unseen-corpus validation.

## Falsification and repair
The independent mathematical model rejected the initial arbitrary signed tie-break (fixture seed 15101): a complementary exact-binary row could be selected instead of the orientation participating in cross-row exclusions. The repair ranks equal-width ALO rows by their signed binary-exclusion degree; both size orders and original-order fallback remain formula-local and bounded. Locally executed model audit: all 12 positive and 20 negative fixtures reproduced; 1,200 seeded random small formulas, 543 satisfiable, 330 Hall deficits, no false refutations. This is mathematical model evidence, not compiled C++ or formal checker evidence. The reproducible model audit is in tools/sparse_hall_model_audit.py; CI separately runs native certification.
