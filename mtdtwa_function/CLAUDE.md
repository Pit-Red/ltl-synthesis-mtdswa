# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Build Commands

```bash
make all          # Build all four binaries
make debug        # Debug build (-g -O0), rebuilds everything
make sanitize     # AddressSanitizer + UBSan build for memory debugging
make clean        # Remove build/ dir and all binaries
```

`make all` defines `NDEBUG` (no asserts); `make debug` and `make sanitize` keep the asserts.

Build outputs:
- `el_solver` — main entry point (`test.cc`)
- `synth_runner` — random LTL synthesis comparison runner
- `tlsf_runner` — single TLSF benchmark solver
- `tlsf_batch` — batch TLSF benchmark solver
- `tree_check` — feasible vs Zielonka tree of the MTDSWA solver on random automata

Run targets (shortcuts that build then execute):
```bash
make run FORMULA="GF a"                                          # el_solver with LTL formula
make synth ARGS="r1,r2 g1,g2 42 20"                             # synth_runner <inputs> <outputs> <seed> <n>
make tlsf ARGS="path/to/spec.tlsf"
make tlsf-batch ARGS="path/to/folder/"
make tlsf-sanity                                                 # small specs with known answers
make tree-check                                                  # feasible vs Zielonka tree, random automata
```

Dependencies: SPOT (`-lspot -lbddx`), searched at `/usr/local/lib` and `/opt/homebrew/lib`.

## Architecture

The project implements game-theoretic LTL synthesis using deterministic automata represented with multi-terminal BDDs (MTDTWA, MTDSWA), built on top of the [SPOT](https://spot.lrde.epita.fr/) formal verification library.

### Core Algorithm (`solve_el_aut.hh/cc`)

`SolveAutEL(aut, controllable_aps)` — the central function. Takes a deterministic complete TWA and a list of AP names controlled by the system (player 0), returns the set of winning states for that player. Internally:
1. Converts the TWA to an MTDTWA via `spot::dtwa_to_mtdtwa`
2. Builds a Zielonka tree from the automaton's acceptance condition
3. Calls `SolveAutEL_t` recursively over the Zielonka tree nodes

`attractor_states(mtdta, hc, vars, w_partition, l_partition, player)` — computes the attractor (fixed-point reachability) for a given player. Uses BDD quantification to handle controllable/uncontrollable variable splits. Player 0 existentially quantifies over controllable vars; player 1 existentially quantifies over uncontrollable vars.

### MTDSWA solver and the feasible tree (`solve_el_aut_swa.hh/cc`, `feasible_tree.hh`)

`SolveAutEL_swa(aut, controllable_aps, stats = nullptr, tree = SwaTree::Feasible)` — the solver the TLSF runners use (`SolveAutEL` has a known bug). `spot::sbacc` + `dtwa_to_mtdswa` + `sinks_as_states`, then the same recursion as `SolveAutEL` over a tree of color sets of alternating polarity:
- `SwaTree::Feasible` (default, `SolveAutEL_swa_ft`): the children of a color set C are the maximal color sets of opposite polarity that are the colors of cyclic SCCs among the trap states (V \ (W ∪ L)) whose colors lie within C. `feasible::FeasibleTree` finds them by an SCC search: an SCC whose colors D have C's polarity is searched again on its states whose colors lie within a maximal subset of D of opposite polarity (`OppositeSubsets`, a copy of Spot's internal `max_models`, GPL-3.0, cached by color set; no Zielonka tree is built). Each such restriction drops a state, so how an SCC is searched depends on its states only and an SCC met again in the same children computation is skipped (`max_opposite_cycles` states the invariant). A node's children are recomputed on entry and after every restart; a child's children at every fixpoint iteration. Do not cache grandchildren across a restart: L grows, W[0] can shrink, and the grandchildren's trap can then contain new states (this gave a wrong verdict in an experiment). Restrict an SCC by subsets of its own colors, not by Zielonka-tree nodes: there an SCC can come back whole, and both skipping it (wrong) and searching it again (exponential on Rabin conditions) failed.
- `SwaTree::Zielonka` (`SolveAutEL_swa_t`): Spot's Zielonka tree, built before solving; kept for cross-checks. Both give the same winning set. Selected with `tlsf_runner --tree=zielonka`, `run_suite.sh -z zielonka`, `bench_runner ... --tree=zielonka`.

Attractors (`attractor_states_swa`) run on `mtbdd_graph::Graph` (`mtbdd_graph.hh`): the MTBDDs of all states as one graph of nodes with parent links, built once per solve in one traversal (a table indexed by BuDDy's node numbers numbers the nodes, no hash map). The same graph gives the feasible tree its successor lists, so the MTBDDs are traversed only once. One attractor call evaluates every undecided state top-down from its root (short-circuit; each node visited keeps its value for the call, stamped with the call so nothing is reset); when a node or state becomes winning, only its parents that this call found losing are re-checked: an OR parent (the player chooses its variable) wins, an AND parent evaluates its other child. The caller can pass a closed part of the seed (`closed`): a set that is already an attractor of the same player with the same or fewer excluded states, so no state outside it and the excluded states can be forced into it in one step. Then a state can win only if it can move to a state outside it that wins: the other states winning at the start are queued, and when a state is taken from the queue its undecided predecessors not evaluated yet are evaluated (each state at most once per call), through the graph's predecessor lists of the states (`Graph::pred_begin`/`pred`, built by `build_predecessors` from the successor lists, feasible tree only). A predecessor list repeats an MTBDD node once per state whose MTBDD reaches it, so the lists can be much longer than the graph (ltl2dba_C2_unreal: 11.5M entries scanned in 13 calls on 2113 nodes); the entries scanned per call are bounded by the number of undecided states at the start, past which the call evaluates the rest as without a closed part. SwaTree::Feasible passes it at all four calls (W[0]: w_partition; L: l_partition; W[2j+2]: W[2j], which W[2j+1] contains; restart: l_partition); SwaTree::Zielonka does not, so tree-check compares the two starts. A wrong `closed` gives a too small attractor, which SWA_ATTR_CHECK catches. `SWA_ATTR_CHECK=1` also computes every attractor the original way (rounds over the states with `bdd_mt_quantify_to_bool`) and aborts on a difference.

Inside the solver, sets of states are `StateBits` (`state_bits.hh`): bitsets over the MTDSWA's states, with word-wise union, difference and comparison; an attractor returns its working set as is. Only the result of `SolveAutEL_swa` is converted to `StateSet` (`std::unordered_set`). `StateBits::size()` counts the bits (one pass over the words), unlike `std::unordered_set::size()`.

`SwaSolveStats`: `graph_ms` (the MTBDD graph) and `tree_ms` (the successor lists, from the graph, and the predecessor lists (feasible), or Spot's tree (Zielonka)) are outside `solve_ms`; `attractor_ms` and `search_ms` (children computations) are parts of `solve_ms`; `tree_nodes` counts the nodes of Spot's Zielonka tree (Zielonka) or the color sets whose maximal subsets of opposite polarity the search computed (feasible); `graph_nodes` the internal MTBDD nodes; `attractor_evals` the states evaluated from their root and `attractor_steps` the nodes evaluated plus the losing parents re-checked.

`HierarchicalChecker` (`HierarchicalChecker.hh/cc`) — validates acceptance marks in the Emerson-Lei game. Maintains an ordered list of `(mark, player)` pairs; `check(mark, player)` returns true if the most relevant stored mark belongs to `player`.

### Entry Points

| File | Binary | Purpose |
|------|--------|---------|
| `test.cc` | `el_solver` | Parses LTL formula, builds automaton, calls `SolveAutEL`, saves DOT/PNG to `img/` |
| `mtdtwa_attractor.cc` | (separate) | Takes LTL formula + marks + controllable APs, outputs JSON bool array of winning states |
| `mtdtwa_attractor_lazy.cc` | (separate) | Lazy variant of attractor binary |
| `invoke_attractory.py` | — | Python wrapper that shells out to attractor binary with 12 predefined test cases |

### Test Infrastructure

- `tests-randaut/` — `tree_check` (`make tree-check`): `SolveAutEL_swa` with `SwaTree::Feasible` and `SwaTree::Zielonka` on random complete deterministic automata (`spot::random_graph`, acceptance as `randaut -A`: parity, Rabin, Streett, generalized Rabin/Büchi, random; state- and transition-based; inputs i1,i2 registered before outputs o1,o2); fails if any winning region differs, printing the automaton in HOA. Run it after any change to the feasible tree.
- `tests-randltl/` — random LTL formula generation (`ltlgen.cc`) and synthesis comparison via `ltlsynt` CLI; the `synth_runner` binary compares `ltlsynt` results against `SolveAutEL`
- `tests-tlsf/` — TLSF tests. `tlsf_runner`/`tlsf_batch` use the MTDSWA backend (`SolveAutEL_swa`) only and compare with an `ltlsynt` reference. `extract_tlsf_info.cc` reads TLSF via syfco (`-f ltl -m fully -os mealy|moore`, so Strict semantics is encoded) and builds the reference (`syfco -f ltlxba -m fully -os mealy | ltlsynt --ins --outs`, lowercase names). Pitfalls: `ltlsynt --tlsf` follows TARGET, not SEMANTICS; ltlsynt cannot do Moore before Spot 2.16, and before 2.17 it lowercases `--ins/--outs` but not the formula. `sanity/` holds small specs with `//STATUS` tags; `scripts/run_suite.sh` runs many files in parallel; MTDSWA and ltlsynt run as separate processes with equal time/memory limits, and it summarizes comparable timing (MTDSWA translate + `SolveAutEL_swa` vs ltlsynt's `--csv` total_time) with per-phase sub-times. `SolveAutEL_swa` takes an optional `SwaSolveStats*` for sub-timings and counters; `tests-common/ltlsynt_csv.hh` parses ltlsynt's `--csv` by column name. `tlsf_runner --backend=lar|acd` runs ltlsynt's back-end (paritize, `split_2step`, `solve_game`) via Spot's library on the same translated automaton, and `run_suite.sh -B lar,acd` compares game parts and game sizes directly (Mealy only). ltlsynt's translator settings are `simul=0,tls-impl=1,wdba-minimize=2` (`-T`). Like ltlsynt, `tlsf_runner` and `bench_runner` first simplify the formula with Spot's `realizability_simplifier` (polarity and global equivalence; `tests-common/prepare_spec.hh`), timed as `simplify` and counted in the MTDSWA total; `--no-simplify` (`run_suite.sh -S`) turns it off. They also decompose it into parts with disjoint outputs as ltlsynt does (`split_independent_formulas`, each part simplified again, translated and solved separately with its own outputs, stopping at the first unrealizable part; `tests-common/prepare_spec.hh`, harness only), timed as `decompose`; stage times and sizes are summed over the parts, printed by `tlsf_runner` as running totals (scripts take a key's last value); `--no-decompose` (`run_suite.sh -D`) turns it off. `tlsf_runner` creates the BDD dictionary (BuDDy's initialization, ~2.5 ms) in the untimed parse step, as ltlsynt does before its timer. SYNTCOMP benchmarks are not in the repo (github.com/SYNTCOMP/benchmarks). `tests-tlsf/timing61.txt` lists the 61 timing files used for quick checks (paths relative to the benchmarks' `tlsf/` folder, without `.tlsf`).

### Global State Pattern

`solve_el_aut.cc` uses module-level globals (`global_mtdta`, `global_aut`, `global_states`, etc.) as a workaround for passing context into BDD callback functions (`is_winning_terminal_with_acc`). All globals are set by `SolveAutEL` before any recursive calls.

### Visualization

`test.cc` uses SPOT's DOT export + `dot -Tpng` to generate automaton images saved to `img/`.
