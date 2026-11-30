# Recurring BVA — proof-aware search-time experiment

Parent 68b7570728d641e637d7eee09e3eaaff98a6b741; experimental flag only, default behavior unchanged.

At a completed root checkpoint, collect unlocked clauses of length 2–8 whose variables are enabled and unassigned. Apply a complete single-round multicenter transformation. Reconstruct exact source IDs from the stable retained prefix and verify the proof-addition suffix before committing. Grow all variable-indexed state, emit pivot-first RAT additions, retire exact source descriptors, eagerly detach obsolete binary watches, remove stale learned IDs, and preserve locked root reasons. Proof database retains the removed source clauses. Search-time extension witnesses are projected out before startup reconstruction.

The deterministic scheduler starts at 10,000 conflicts by default, runs on restart checkpoints, resets its interval after a successful transform, and doubles it after a no-gain round. Maximum 16 attempts and 16 extensions (including startup), 2 million work units per attempt, 8 million total live work by default. Root start 0 is available for certification. Size gates match the bounded startup implementation. The budget counts descriptor/literal scans and the existing BVA algorithm's charged operations; it is not a hard instruction-count bound.

Acceptance: root reason/compaction invariants, repeated solver use, exhausted budgets, original SAT model and independently checked UNSAT proofs, actual restart-triggered commits, and separate same-binary 60-second frozen-30 qualification. No adoption on correctness alone. SOTA unverified.
