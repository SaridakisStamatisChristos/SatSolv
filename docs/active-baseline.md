# Active development baseline: SatSolv-X cooperation

Owner-directed consolidation after the successful singleton screen, 2026-12-13. The active development baseline is the exact cooperation arm, not a combination of the five experimental X policies. CLI defaults are unchanged for backward compatibility. This is a screened research baseline, not a repeat-qualified release or general SOTA claim.

## Results and provenance

- Source: [32170ca5](https://github.com/SaridakisStamatisChristos/SatSolv/commit/32170ca5d990bd43468564a710b2d10b04a85203); tested merge tree ff526b1d8f60be42661cc8fc800049e03d80f12d.
- [Complete 270-observation screen](https://github.com/SaridakisStamatisChristos/SatSolv/actions/runs/49135166547) and [standard CI](https://github.com/SaridakisStamatisChristos/SatSolv/actions/runs/49135166563) passed.
- Cooperation 17/30 verified solves, PAR2 57.69906389803334; pinned Kissat 4.0.4 15/30, PAR2 63.282791605533326 (8.82% lower PAR2). Exact v41 and v22 each 15/30. All historical v19 solves retained; no solve lost versus paired native controls. SCPC and STB recovered. DivS time regression remains open.
- Machine-readable [consolidation ledger](../evidence/core-x-baseline.json); raw aggregate [artifact](https://github.com/SaridakisStamatisChristos/SatSolv/actions/runs/49135166547/artifacts/16686842332).
- Historical [v19 baseline](core-v19-baseline-archive.md) remains the rollback and last repeatability caveat reference. Historical flags and evidence must not be overwritten.

## Recommended screened invocation

```bash
./build/satsolv instance.cnf --proof instance.proof --stats-json stats.json --time-limit 60 --seed 1 --experimental-target-phases --search-warmup 1000000 --experimental-fast-core --experimental-literal-cache --experimental-parity-lrat --experimental-parity-or-collapse --experimental-parity-cardinality --experimental-parity-sparse-hall --experimental-local-walk --experimental-split-probe --experimental-quotient-reach --experimental-specialized-hotpath --experimental-walk-tick-trigger --experimental-walk-reduced --experimental-x-cooperate
```

Check SAT against the original CNF, and UNSAT using the proof format recorded in stats.json (DRAT or LRAT). Do not use the other X policies by default: their singleton screen did not meet the gate. The one-seed frozen development corpus is not an independent holdout.

## Automation and next gate

Standard correctness, sanitizer and differential CI remain automatic. The full historical nine-arm singleton screen is manual-only; do not rerun it on ordinary pushes. Preserve the focused X certification command in standard CI. Further work starts from main after consolidation, with a separate confirmation branch for the exact cooperation configuration, paired repeats, feedback ablation and the DivS regression. Any subsequent successor must retain the 17 named baseline solves and improve paired performance under preregistered conditions; distinguish screening from repeatability. Modern comparator builds, certificate adapters and the frozen 167-case final holdout remain outstanding. Do not tune on final data.

## Preserved research checkpoints

- Activation/timeout diagnostics: research/satsolv-x-diagnostics, 39d6d3f1bd102280ce5b600b9a86309883993954, [passing run](https://github.com/SaridakisStamatisChristos/SatSolv/actions/runs/49136407185).
- 2026 dataset resolution: research/satsolv-x-qualification, 9f7918359a52f0b9e4342acf79c1c25db851b974, [passing run](https://github.com/SaridakisStamatisChristos/SatSolv/actions/runs/49136663377). 166 training/validation inputs resolved; 167 final inputs reserved.
- Prior main: 52557720bc87ed93596c49fe356ce3a4ade06618. Exact v19: 6fc20a222624403506035fe04a64a0908da65944. No historical branch deletion or history rewriting.
