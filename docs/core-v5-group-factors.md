# Core v5: complete group rectangles

Parent 1e4e82d0ffcd5847db3d87fbe003a97d2b978668. The previous multi-center single-literal factoring policy lost two certified solves and remains disabled. This new experiment is separate, not a resubmission of that policy.

R1: Factor a complete Cartesian product of disjunction groups A_i and B_j. Each original (A_i OR B_j) is replaced by (x OR A_i) and (not x OR B_j) with a fresh x. Both existential projection and RAT pivot order follow from the complete product. The CNF source index verifies every product explicitly. No source deletion is emitted to the proof checker.

R2: Search both sides of nonempty partitions of clauses up to eight literals, with group sizes 1–4; symmetric adjacency and sparse overlap counts avoid materializing the full pair index. Permit clause-count-neutral transforms only if literal count strictly decreases; calculate savings from unique source IDs. Bound graph edges at 2M, proposals per seed at 8, side size at 64, extensions at 128 and input clauses at 300k. Budget counts charged visits, not instructions; sorting and allocation are bounded but not individually charged. Cancellation returns only committed rounds, never moved-from input.

R3: Preserve defaults and previous experiments. Compare exact optimization combination (heap/reduction/literal cache) independently of group factoring. Frozen-30 original certification, fixed 60s/4GiB/300s proof contract. New structural screen is diagnostic; no promotion without certified gains and no losses on the frozen corpus and external holdout. SOTA unverified until broader comparisons.

Implementation scope: startup factoring only, no live-cache/variable-growth integration.
