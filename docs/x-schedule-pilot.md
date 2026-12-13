# X decision-gap scheduler pilot

Frozen before pilot execution. Parent 474b34ccb4a633fd9939fd547ac4f55af369b4f6, confirmation run 49141749442 is pinned and remains unchanged. This branch is a successor, not a reinterpretation of that run. Full confirmation is manual-only going forward.

Observed development evidence (run 49135166547): DivS cooperative walker solved after 378 flips, 73,372,951 charged work, 73,728 CDCL conflicts, 1,599,746 decisions and 31.36s. v41 reduced walk solved after 367 flips, 89,141,227 work, 17,053 conflicts, 383,447 decisions, 7.73s. This is a scheduling hypothesis, not a causal conclusion: similar flip counts do not prove equal algorithmic effort.

Opt-in gap 131072 (2^17) adds a decision-count deadline between existing conflict-count deadlines, using a nominal four decisions per 32768-conflict interval. First trigger unchanged. No extra slices, work budget, time budget, formula-specific routing or feedback changes. Default gap zero preserves existing semantics. Counters expose early triggers. Tiny independent UNSAT proof fixtures verify activation, disabled identity and bounds.

Six predeclared development cases: DivS target, SCPC and STB recovered solves, rbsat and clqcolor slowdown sentinels, brent known miss. 12 paired observations, exact same binary, common seed/resource limits, no new historical comparator build. Pilot requires retain all five historically solved cases, no paired loss, PAR2 nonregression, at least 20% DivS wall-time reduction and actual early-trigger activity on DivS. Full-corpus and repeat gates remain mandatory before promotion. No tuning on 2026 final data. If the pilot fails, retain evidence, do not relax thresholds.
