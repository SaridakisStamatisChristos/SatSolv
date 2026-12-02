# Active baseline: Core v17

Qualified source [53f6854](https://github.com/SaridakisStamatisChristos/SatSolv/commit/53f685433993c153da51f77ecaa0f0cbde60c7d0), merged via PR #48. [Qualification](https://github.com/SaridakisStamatisChristos/SatSolv/actions/runs/46955087090) and [standard CI](https://github.com/SaridakisStamatisChristos/SatSolv/actions/runs/46955087096): 11/11 jobs passed. Frozen 30-case corpus: 15 verified solves, PAR-2 63.82046704016667; pinned Kissat 15, 63.62799477549999. All 14 v15 solves retained, plus DivS_568_11.cnf.sanitized.cnf (SAT, 45.839s). All 84 local-walk CLI certification observations passed, including 16 checked rescue models. Historical timings are not paired comparisons.

## Current automation
Only standard CI and current qualification are active. All 15 named v17 solves must be retained, no invalid answers. Current candidate vs pinned Kissat only, no legacy solver performance arms. Prior workflow history and evidence remain preserved. A successor must gain at least one solve while retaining the whole roster; strict numerical superiority additionally requires lower PAR-2 than Kissat. No global SOTA claim.

## Qualified invocation
```bash
./build/satsolv instance.cnf --proof instance.proof --stats-json stats.json --time-limit 60 --seed 1 --experimental-target-phases --search-warmup 1000000 --experimental-fast-core --experimental-literal-cache --experimental-parity-lrat --experimental-parity-or-collapse --experimental-parity-cardinality --experimental-parity-sparse-hall --experimental-local-walk
```
Mixed proof format selected by stats.json. CLI defaults remain unchanged for compatibility. Baseline ledger: evidence/core-v17-baseline.json. v15 evidence retained for provenance, v16 negative experiment not incorporated.
