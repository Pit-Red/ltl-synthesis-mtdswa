# ltl-synthesis-mtd(twa/swa)

Game-theoretic LTL synthesis using deterministic automata represented with multi-terminal BDDs (MTBDDs), built on top of the [Spot](https://spot.lrde.epita.fr/) formal verification library.

Given an LTL specification and a partition of atomic propositions into controllable (system) and uncontrollable (environment), the solver determines whether the specification is realizable and computes the set of winning states.

Two solver backends are available:

- **MTDTWA** (`SolveAutEL`) — uses transition-based acceptance via `spot::dtwa_to_mtdtwa`
- **MTDSWA** (`SolveAutEL_swa`) — uses state-based acceptance via `spot::dtwa_to_mtdswa`. The automaton is first converted from transition-based to state-based acceptance using `spot::sbacc()` (which moves acceptance marks from edges to states). This variant avoids a bug where `dtwa_to_mtdtwa` collapses accepting sink states into `bddtrue`, bypassing the terminal callback. With `mtdswa` + `sinks_as_states()`, sinks become proper states with acceptance colors that the `HierarchicalChecker` can evaluate.

## Prerequisites

| Dependency | Version | Purpose |
|------------|---------|---------|
| **g++** | C++17 support | Compiler |
| **[Spot](https://spot.lrde.epita.fr/install.html)** | >= 2.12 | Automata & LTL library (`libspot`, `libbddx`) |
| **[syfco](https://github.com/reactive-systems/syfco)** | latest | TLSF specification parser (only needed for TLSF benchmarks) |
| **Graphviz** | any | Automaton visualization (`dot` command, optional) |

## Installing Spot

Spot is the core dependency. Install it so that `libspot` and `libbddx` are available on your library path.

### From a tarball (recommended)

Download the latest release from https://spot.lrde.epita.fr/install.html, then:

```bash
./configure
make -j$(nproc)
sudo make install
```

### With Homebrew (macOS)

```bash
brew install spot
```

### With apt (Debian/Ubuntu)

Follow the instructions at https://spot.lrde.epita.fr/install.html to add the Spot repository, then:

```bash
sudo apt install libspot-dev
```

### Verify installation

```bash
# Both should resolve without errors
echo '#include <spot/twa/twagraph.hh>' | g++ -std=c++17 -x c++ -c - -o /dev/null
echo 'int main(){}' | g++ -x c++ - -lspot -lbddx -o /dev/null
```

## Building

All build commands are run from the `mtdtwa_function/` directory:

```bash
cd mtdtwa_function
make all        # Build all binaries
make debug      # Debug build (-g -O0)
make sanitize   # AddressSanitizer + UBSan build
make clean      # Remove build artifacts
```

`make all` defines `NDEBUG` (no asserts); `make debug` and `make sanitize` keep the asserts.

This produces these binaries:

| Binary | Description |
|--------|-------------|
| `el_solver` | Main solver — parses an LTL formula, builds the automaton, solves the Emerson-Lei game |
| `synth_runner` | Generates random LTL formulas and compares results against `ltlsynt` |
| `tlsf_runner` | Solves a single TLSF file with MTDSWA and compares the verdict with `ltlsynt` |
| `tlsf_batch` | Same for every TLSF file under a folder; writes `results.csv` |
| `tree_check` | Cross-checks the MTDSWA solver's two trees (feasible, Zielonka) on random automata |

## Usage

```bash
# Solve an LTL formula (runs both backends and compares results by default)
make run FORMULA="GF a"

# Specify controllable variables
make run FORMULA="GF a & GF b" CONTR_VRB="a"

# Run a specific backend only
make run-twa FORMULA="GF a"    # MTDTWA backend only
make run-swa FORMULA="GF a"    # MTDSWA backend only

# Random LTL synthesis comparison: <inputs> <outputs> <seed> <n_samples>
make synth ARGS="r1,r2 g1,g2 42 20"        # both backends
make synth-twa ARGS="r1,r2 g1,g2 42 20"    # MTDTWA only
make synth-swa ARGS="r1,r2 g1,g2 42 20"    # MTDSWA only

# TLSF benchmarks (requires syfco and ltlsynt on PATH)
make tlsf ARGS="path/to/spec.tlsf"
make tlsf-batch ARGS="path/to/benchmark/folder/"
make tlsf-sanity                       # small specs with known answers

# The MTDSWA solver's feasible tree against Spot's Zielonka tree: the same
# winning region on random deterministic automata (7 acceptance families,
# state- and transition-based); ARGS="N SEED", N automata per configuration
make tree-check
```

The solver backend can also be controlled via the `EL_SOLVER` environment variable: `twa`, `swa`, or `both` (default).

### TLSF tests

`tlsf_runner` uses the MTDSWA backend only. It reads the specification
under its TLSF `SEMANTICS` (Mealy, Moore, Strict,Mealy, Strict,Moore),
reports whether it is realizable, and compares with an `ltlsynt` reference.
Since `ltlsynt` cannot solve Moore games, the reference first converts the
specification to Mealy semantics with `syfco -os mealy`. Exit code:
0 = match, 1 = mismatch, 2 = inconclusive (error or timeout).
`--no-ltlsynt` and `--ltlsynt-only` run one side; `--ltlsynt-opts='...'`
passes options to ltlsynt (e.g. `--algo=acd`). `--tree=zielonka` makes
MTDSWA recurse over Spot's Zielonka tree instead of the feasible tree (see
the algorithm overview); `run_suite.sh -z zielonka` and
`bench_runner ... --tree=zielonka` do the same.

For many files, `tests-tlsf/scripts/run_suite.sh` runs MTDSWA and ltlsynt
on each file as two separate processes with the same time and memory limit,
in parallel over files, and summarizes correctness and timing. It also
checks MTDSWA against the `//STATUS` tags used by SYNTCOMP:

```bash
# SYNTCOMP benchmarks: git clone https://github.com/SYNTCOMP/benchmarks
tests-tlsf/scripts/run_suite.sh -j 5 -t 90 -o results/syntcomp ~/benchmarks/tlsf

# The same benchmarks under Moore semantics (SYNTCOMP is almost all Mealy)
tests-tlsf/scripts/make_moore_variants.sh ~/benchmarks/tlsf /tmp/tlsf-moore
tests-tlsf/scripts/run_suite.sh -j 5 -t 90 -o results/syntcomp-moore /tmp/tlsf-moore
```

See `tests-tlsf/sanity/README.md` for the small hand-written specs.

### Timing

Both runners report comparable times (wall clock, milliseconds, measured
inside the process) together with where the time is spent:

| | MTDSWA | ltlsynt |
|---|---|---|
| Comparable total | `simplify` + `decompose` + `translate` + `SolveAutEL_swa`, summed over the parts | ltlsynt's own `total_time` (`--csv`) |
| Parts | `simplify` (ltlsynt's formula simplification, see below), `decompose` (ltlsynt's decomposition, see below), `translate` (LTL to deterministic automaton), `sbacc`, `setup`, `build` (MTDSWA), `graph` (the MTBDDs as one graph, for the attractors), `tree` (successor lists for the feasible tree, taken from the graph, or the Zielonka tree), `solve` (of which `attractor` and, for the feasible tree, `search`: computing children) | `trans`, `split`, `todpa`, `solve`, rest = simplification/decomposition/bypass |
| Not included | syfco, formula parsing, BuDDy's initialization, process start-up (reported separately) | the same |

`SolveAutEL_swa` fills a `SwaSolveStats` (sub-times, sizes, attractor
counts) when given a pointer to one. `run_suite.sh` writes all parts to
`results.tsv` and prints totals, geometric-mean time ratios (overall,
translation only, game part only), and the share of each phase.

The translation usually dominates, and the two sides translate with
different Spot settings: ltlsynt uses `simul=0,tls-impl=1,wdba-minimize=2`
(faster, larger automata), MTDSWA Spot's defaults.
`tlsf_runner --trans-opts='simul=0,tls-impl=1,wdba-minimize=2'` (or
`run_suite.sh -T '...'`) gives MTDSWA ltlsynt's settings.

Before translating, ltlsynt simplifies the formula (its defaults
`--polarity=yes --global-equivalence=yes`): a proposition that occurs with
one polarity only is fixed (an input to the value worse for the system, an
output to the better one), and of literals that the formula's top-level
invariants make equivalent only one is kept (an output may become a copy of
an input).  This preserves realizability.  `tlsf_runner` and `bench_runner`
apply the same simplification (`tests-common/prepare_spec.hh`,
Spot's `realizability_simplifier`) to the formula MTDSWA and the back-ends
translate; `--no-simplify` (`run_suite.sh -S`) translates it as given.

ltlsynt then splits the specification into parts with disjoint outputs
(`--decompose`, on by default; Spot's `split_independent_formulas`): it
rewrites the formula to expose a top-level conjunction (`G` and `X`
distributed over `&`, `φ -> (a & b)` into `(φ -> a) & (φ -> b)`, and a
top-level assume-guarantee implication split as in Finkbeiner et al.,
NFM'21) and groups the conjuncts that share an output.  Each part is
simplified again and solved on its own; the specification is realizable iff
every part is, so the first unrealizable part decides.  The runners do the
same (`tests-common/prepare_spec.hh`, harness code only: the solver gets
one part at a time, with that part's outputs); `--no-decompose`
(`run_suite.sh -D`) translates the formula as one.  With several parts the
stage times and sizes are sums over the parts; `results.tsv` has the number
of parts and the largest part's automaton (`parts`, `max_part_states`, as
ltlsynt's `l_subspecs`, `l_max_trans_states`).  ltlsynt also decides some
parts without translating them (its bypass for simple patterns, and its
direct MTDSWA construction for obligations); the runners translate every
part.

#### Back-ends on the same automaton

The whole-pipeline comparison mixes in differences in translation and
compares games of different sizes: after translation, ltlsynt splits the
automaton and turns it into a (larger) parity game, while MTDSWA converts it
to MTBDDs and solves a (smaller) Emerson-Lei game. To compare the game
parts directly, `tlsf_runner --backend=lar|acd` runs ltlsynt's back-end
through Spot's library (as `spot::ltl_to_game` does: `to_parity` +
`reduce_parity_here` or `acd_transform`, then `split_2step`, then
`solve_game`) on the automaton MTDSWA would get. `run_suite.sh -B lar,acd`
runs each back-end as its own process with the same limits, checks that the
automaton is the same, reports the time of each step (for MTDSWA including
`sbacc` and the MTBDD conversion) and the game sizes (MTDSWA states vs.
states of the split parity game), and fails if a back-end's verdict differs
from MTDSWA's. Spot's games let the environment move first, so this works
for Mealy specifications only. For the Moore variants, ltlsynt solves the
syfco-converted Mealy formula, so the two sides solve different (but
equivalent) problems.

Times below about 1 ms are dominated by noise. `bench_runner` (random
formulas) runs MTDSWA warm in one process but starts ltlsynt cold for every
formula; the TLSF suite runs both sides cold. CSVs in `csv_results/` from
before this change time `SolveAutEL_swa` only (no translation) and are not
comparable with ltlsynt's times.

### Debug tracing

Set `EL_TRACE=1` to get colored, indented trace output of the solving algorithm:

```bash
EL_TRACE=1 ./el_solver "GF a & GF b" "a"
```

## Project structure

```
mtdtwa_function/
├── solve_el_aut.cc/hh          Core EL game solver — MTDTWA backend (SolveAutEL)
├── solve_el_aut_swa.cc/hh      Core EL game solver — MTDSWA backend (SolveAutEL_swa)
├── feasible_tree.hh            Feasible tree: children from the cycles of the current trap
├── mtbdd_graph.hh              The MTBDDs as one graph: attractors, successor lists
├── state_bits.hh               Sets of states as bitsets, inside the MTDSWA solver
├── HierarchicalChecker.cc/hh   Acceptance condition checker
├── test.cc                     el_solver entry point
├── mtdtwa_attractor.cc         Attractor computation binary
├── mtdtwa_attractor_lazy.cc    Lazy attractor variant
├── invoke_attractory.py        Python wrapper for attractor tests
├── makefile                    Build system
├── tests-randltl/              Random LTL synthesis tests
│   ├── test_synth.cc           synth_runner entry point
│   ├── ltlgen.cc/hh            Random LTL formula generator
│   └── ltlsynt.cc/hh           ltlsynt CLI wrapper
├── tests-randaut/              Random automata tests
│   └── check_trees.cc          tree_check: feasible vs Zielonka tree
└── tests-tlsf/                 TLSF benchmark tests
    ├── test_tlsf.cc            tlsf_runner entry point
    ├── test_tlsf_batch.cc      tlsf_batch entry point
    ├── extract_tlsf_info.cc/hh TLSF reader (syfco) and ltlsynt reference
    ├── sanity/                 Small specs with known answers
    └── scripts/                Parallel suite runner, Moore-variant generator
```

## Algorithm overview

1. Parse the LTL formula and build a deterministic complete TWA using Spot
2. Convert the TWA to an MTBDD-based deterministic automaton (the transitions of each state are one multi-terminal BDD over the atomic propositions, whose leaves are the successors):
   - **MTDTWA path**: `spot::dtwa_to_mtdtwa` (transition-based acceptance)
   - **MTDSWA path**: `spot::sbacc` (converts acceptance marks from edges to states) + `spot::dtwa_to_mtdswa` + `sinks_as_states()` (state-based acceptance)
3. Recursively solve the Emerson-Lei game over a tree of color sets of alternating polarity:
   - **MTDTWA path**: the Zielonka tree of the acceptance condition (children of a color set: its maximal subsets of opposite polarity)
   - **MTDSWA path**: by default the *feasible tree* (`feasible_tree.hh`): the children of a color set C are the maximal color sets of opposite polarity that a cycle of the game can realize, i.e. the colors of SCCs among the states of the current trap whose colors lie within C. They are computed during solving, from the current trap, by an SCC search: an SCC whose colors D have C's polarity is searched again on its states whose colors lie within a maximal subset of D of opposite polarity (no Zielonka tree is built). The feasible tree is usually much smaller than the Zielonka tree. `SwaTree::Zielonka` (`--tree=zielonka`) uses Spot's Zielonka tree instead; both give the same winning set
4. Compute attractors — Player 0 (system) chooses the controllable variables, Player 1 (environment) the uncontrollable ones:
   - **MTDTWA path**: BDD quantification (existential over the player's variables, universal over the others), in rounds over all states until a round adds nothing
   - **MTDSWA path**: on one explicit graph of the MTBDD nodes with parent links (`mtbdd_graph.hh`), built once per solve. Each undecided state is evaluated top-down at most once per call; after that, only the parents of a node that becomes winning are re-checked. When the seed is the previous attractor plus something new (always so in the feasible-tree recursion), only the predecessors of the new states and of the states that win are evaluated, up to a bound on the predecessor entries scanned (the number of undecided states), past which the rest is evaluated
5. Return the set of winning states for Player 0

### MTDSWA sink handling

The MTDSWA backend identifies accepting sink states (self-loop terminals whose color satisfies the acceptance condition) and treats them as absolute wins for the accepting player, bypassing the `HierarchicalChecker`. This correctly handles cases where the MTDTWA backend would collapse such sinks into `bddtrue` and lose acceptance information.
