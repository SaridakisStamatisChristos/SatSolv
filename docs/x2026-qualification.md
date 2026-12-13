# SatSolv-X qualification preregistration

Frozen before the initial singleton screen has produced an aggregate result. Source: official 2026 selected metadata, commit 3e2dee7cf5aa643c77bf946280a3c1c520756ef9. No runtime or candidate result used to split.

- 167 final cases have families and recorded identifiers absent from nine audited repository manifests. This is a conservative metadata-defined holdout, not proof of semantic independence.
- 115 training, 51 validation, 67 exact recorded identifiers excluded from tuning and final testing. Training and validation are grouped by family. All 400 are retained for separately labeled official replication.
- Resolve and hash original/decompressed inputs before execution. No silent replacement or dropped cases. Unknown official labels are not treated as ground truth; certified witnesses and independently checked proofs determine result validity.
- First select singletons using the existing frozen gate. Replicate successful configurations against v22/v41 on matched CPU, then factorial combinations only if supported. Do not select or retune using the final split. Record binary hashes, seeds, compiler, host, CPU, RSS, proof status and censored timeouts. Publish losses and all outcomes.
- The current historical gate remains unchanged. The external track requires validated current comparator adapters and their certificate formats, matched resource limits, complete case accounting, and repeated measurements. This commit freezes metadata; it does not resolve CNFs, run comparisons, establish a new winner or authorize promotion.

Reproduce split: `python3 tools/x_dataset.py`.
