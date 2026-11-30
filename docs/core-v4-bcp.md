# Exact BCP hot-path experiments

Parent 48175a05b81c3b41b8d0707567df3bda57ba5e3c. Same binary, opt-in independently controlled mechanisms.

`--experimental-fast-bcp`: reuse literal value already read during propagation and bypass duplicate enqueue value checks only when an assignment is known unassigned. Watch order, conflict selection, reason locks, proof order, work counters, and search policy are unchanged. `--experimental-literal-cache`: additionally mirror positive/negative literal values in a compact byte array maintained on enqueue, backtrack and reset. The original signed assignment array remains authoritative and independent tests compare all mirror values.

Tests: existing full native suite; explicit root and non-root cache invariants; deterministic hard UNSAT trajectory equivalence; 560 independent original-CNF checks with exact output, proof bytes and counters for exact arms. Four fixed eight-second instrumented profiles discriminate speed from search. Negative performance evidence blocks adoption. Full frozen-30 and holdout required after a positive screen.

Integration boundary: this branch is a sibling of the live-BVA branch. Before combining cached BCP and dynamic variable growth, extend literal-cache storage on live growth and independently reverify combined contracts. No SOTA claim.
