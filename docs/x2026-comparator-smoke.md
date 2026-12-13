# Official comparator entrypoint smoke

The completed 166-input resolution is preserved and its workflow is now manual-only. No final inputs are accessed. Four exact official submissions are selected by archive inventory: biere/kissat, biere/cadical3, guo/kissat-ae-hucb, oertel/satsuma-lex-kissat. These are exact archive directory names; the Oertel bundle contains lex entries, so do not equate it with an unverified satsuma-iter variant.

The official submission contract is documented at https://satcompetition.github.io/2026/nhr.html (build.sh without arguments, run.sh with CNF and proof directory). SHA-256 and Git blob identities are pinned. In a read-only-permission, ephemeral CI job, archives are safely extracted, exact build and run scripts hashed and recorded, and tiny original-CNF SAT and nontrivial pigeonhole UNSAT outcomes independently checked. No unsupported proof declaration is treated as verified. No performance claim, no holdout access, no substitute binaries. This is a preflight, not competitive qualification.

## Extraction repair
Run 49142015553 stopped at the safe tar filter: the Oertel archive contains an absolute generated makefile symlink. Unsafe symbolic links are now explicitly omitted and logged; the data filter is still enforced for every other member, and each archive is independently handled. No substitution of source files or relaxation of proof gates. The original build scripts must succeed in this relocated environment; if they do not, the entry is blocked.
