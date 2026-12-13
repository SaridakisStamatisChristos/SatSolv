# Active baseline: Core v19

Qualified source [6fc20a2](https://github.com/SaridakisStamatisChristos/SatSolv/commit/6fc20a222624403506035fe04a64a0908da65944), merged via PR #50. [Qualification](https://github.com/SaridakisStamatisChristos/SatSolv/actions/runs/46977561360) and [standard CI](https://github.com/SaridakisStamatisChristos/SatSolv/actions/runs/46977561403): all 11 jobs passed. Frozen 30-case corpus: 16 verified solves, PAR-2 60.931663484666664; pinned Kissat 15, PAR-2 62.967735406066666. Strict numerical superiority on this corpus (3.23% lower PAR-2); no general SOTA or statistical superiority claim. All 15 v17 solves retained, plus SCPC-800-43.cnf (SAT, 45.094s; Kissat timeout). All 96 split-probe CLI observations passed, with 32 derived units and 26 conditional binaries. Historical timings are not paired comparisons.

## Current automation
Only standard CI and current qualification are active. Retain all 16 named v19 solves, reject incorrect or unverified answers, require strict superiority against pinned Kissat on the frozen corpus. A successor must gain at least one solve (>=17) without losing any of the 16. No older solver performance arms. Preserve feature correctness checks and prior evidence. Wider held-out validation is necessary before any general superiority claim.

## Qualified invocation
```bash
./build/satsolv instance.cnf --proof instance.proof --stats-json stats.json --time-limit 60 --seed 1 --experimental-target-phases --search-warmup 1000000 --experimental-fast-core --experimental-literal-cache --experimental-parity-lrat --experimental-parity-or-collapse --experimental-parity-cardinality --experimental-parity-sparse-hall --experimental-local-walk --experimental-split-probe
```

Mixed proof format selected by stats.json. CLI defaults unchanged for compatibility. Ledger: evidence/core-v19-baseline.json. v15/v17 evidence retained; v16/v18 negative experiments not incorporated.
