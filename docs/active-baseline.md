# Active baseline: Core v15

Core v15 is the sole development baseline. The qualified source is [e4e9da7](https://github.com/SaridakisStamatisChristos/SatSolv/commit/e4e9da7c8f779a5717d9384d76ece62d1f55929f), with [eight successful qualification jobs](https://github.com/SaridakisStamatisChristos/SatSolv/actions/runs/46907738616). On the frozen 30-case corpus: 14 verified solves, PAR-2 66.3411450406, zero losses against v13. Pinned Kissat: 15 solves, PAR-2 62.8265226191. The unique new gain was intervals7.cnf, certified UNSAT in 0.142 s; both v13 and Kissat timed out.

## Active automation
- CI: unchanged native build, correctness, sanitizer and differential suites. Feature-level ablations of the current executable remain correctness tests, not historical version benchmarks.
- Current Core v15 qualification: signed Hall model audit, 128 native observations, 12 CakeML proof replays and frozen six-shard current profile vs pinned Kissat only. No older SatSolv performance arm. Preserve all 14 named baseline solves and reject crashes/invalid answers. PAR-2 is reported against recorded v15 data; historical timings are not paired measurements. Future speedup claims require a fresh paired comparison against v15, not any earlier version.
- Previous workflow definitions are archived outside .github/workflows, with exact bytes retained. Their historical results, including failures, are not reclassified or erased.

## Qualified invocation
```bash
./build/satsolv instance.cnf --proof instance.proof --stats-json stats.json --time-limit 60 --seed 1 --experimental-target-phases --search-warmup 1000000 --experimental-fast-core --experimental-literal-cache --experimental-parity-lrat --experimental-parity-or-collapse --experimental-parity-cardinality --experimental-parity-sparse-hall
```

This is the qualified mixed-proof profile; use stats.json proof_format to select DRAT or LRAT independently. Legacy CLI defaults are deliberately unchanged to preserve existing DRAT callers. The actual solver source is v15 and all future research should branch from this consolidated baseline. No v14 code is imported.

The consolidation itself changes automation and documentation only; native solver source is byte-for-byte identical to the qualified v15 revision. New retention automation requires its own CI evidence before merger. No general SOTA claim.
