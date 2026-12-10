# AGENTS.md — LTL synthesis with MTDSWA

Repository: `Pit-Red/ltl-synthesis-mtdswa`. Research code: game-based LTL
synthesis on deterministic automata represented with multi-terminal BDDs,
built on Spot.

This file is the working protocol for anyone, human or agent, changing the
repository. Changes to it are proposed to the user first.

## Layout

```
mtdtwa_function/            All code: solver, harness, tests (run make there).
mtdtwa_function/CLAUDE.md   Architecture, build and test commands. Read it first.
README.md                   Overview and installation.
AGENTS.md                   This protocol.
CLAUDE.md                   Imports this protocol for Claude Code.
LOG.md                      The project log (append-only, see below).
.githooks/pre-commit        Refuses commits that change text already in LOG.md.
```

After cloning, enable the hook once: `git config core.hooksPath .githooks`

The SYNTCOMP benchmarks and all experiments live outside the repository.
Each experiment has its own folder, `../mtdswa-experiments/<topic>/`.

## Code is written to be read

1. Code is written for a reader who knows the algorithm, not only for its
   author. It follows the algorithm's pseudo-code: same structure, same
   names where possible. Where it departs from it, a comment says how and
   why.
2. Names say what a value is (`parent`, `child`, `parent_pos`), not `x`,
   `k`, `y`. Short names only for indices of short loops.
3. Plain loops, named functions and explicit conditions are preferred to
   lambdas, bit tricks, clever templates and dense one-liners. If a piece
   of code needs a long comment to explain a trick, rewrite it instead.
4. Comments explain what the code does and why it is correct (invariants,
   stated where they are relied on). They do not tell history: no comments
   about removed code, earlier versions or experiments. History belongs in
   commit messages and in LOG.md.
5. No dead code, unused parameters or unused globals. No experimental
   switches in the solver: variants are tried in scratch copies outside the
   repository. Checks against a reference implementation (such as
   `SWA_ATTR_CHECK`) are fine.
6. Code copied from Spot or elsewhere says where it comes from and under
   which license.

## Code is not over-optimized

1. Write the clear version first.
2. Make code faster only when a measurement shows that this code is where
   the time goes, and the gain is clearly larger than the noise (paired,
   alternating runs on benchmark files).
3. If the faster version is harder to read, show both versions and the
   numbers to the user, who decides. A small gain does not justify harder
   code.
4. When code stays in a less obvious form for speed, a comment says so and
   gives the measurement (see the header of `state_bits.hh`).
5. A speed-up does not change results: the same winning regions on the
   timing files, and for pure refactorings the same counters.

## Correctness checks

Before a solver change is proposed for review:
- `make tree-check` (feasible vs Zielonka tree on random automata), after
  any change to the feasible tree; with `SWA_ATTR_CHECK=1` after any change
  to the attractor;
- `make tlsf-sanity`;
- random formulas against ltlsynt, `synth_runner r1,r2 g1,g2 SEED 100 SIZE`
  with (SEED, SIZE) = (42, 15), (123, 20), (7, 25), (2026, 30);
- for refactorings and speed-ups: the 61 timing files
  (`mtdtwa_function/tests-tlsf/timing61.txt`: paths relative to the `tlsf/`
  folder of the SYNTCOMP benchmarks, without `.tlsf`), with the same
  winning regions as before the change.

Use the MTDSWA solver (`SolveAutEL_swa`). `SolveAutEL` (MTDTWA) has a known
bug.

## Measurements

- Timings against ltlsynt are comparable only with ltlsynt's translator
  settings (`-T 'simul=0,tls-impl=1,wdba-minimize=2'`), both sides as
  separate processes with the same limits, and times taken inside the
  processes (`run_suite.sh` does all of this).
- Preprocessing that ltlsynt does before solving (simplification,
  decomposition) belongs to the harness (`tests-common/`), not the solver.
- When comparing with ltlsynt, leave out the files where ltlsynt solves
  some or all parts without a game (obligation synthesis or its bypass;
  `ltlsynt --verbose` shows them). Only the solvers are compared: Spot will
  put the same shortcuts in front of MTDSWA. These files stay in the suite
  for comparing MTDSWA with other versions of itself.
- Quick checks use the 61 timing files. A full SYNTCOMP run (959 files,
  about 4 hours) is done only when the user asks.
- Each experiment folder has a README.md: what was measured, with which
  binary or commit, how to run it again, and the results.

## Git

1. Work on a branch off an up-to-date `main` (a collaborator also commits
   to `main`).
2. Use the repository's local git identity. Never change the global git
   configuration.
3. The user reviews commits before they reach `main`. Changes found in
   review are folded into the commit that introduced the code. A commit
   that is on `main` is never rewritten.
4. `main` is updated by pushing (this repository uses no pull requests),
   and only with the user's approval.
5. Ask before pushing, before deleting branches or experiment folders, and
   before long runs.

## The log (LOG.md)

LOG.md is a short record of everything that was done: code changes,
experiments and their results, bugs found, and decisions, including
decisions not to do something.

1. Append-only. An entry is never changed, deleted or moved after it is
   added. A correction is a new entry that names the entry it corrects.
   The pre-commit hook refuses commits that change text already in LOG.md.
2. Entries are proposed, not written. At the end of a piece of work the
   agent proposes the entry's text; it is added only after the user
   approves it, word for word as approved.
3. One entry per piece of work, a few sentences: what was done, why, the
   result (with numbers, if any), and where to find more.
4. A commit is named by its hash only once it is on `main`; before that, by
   its subject line.
5. The log is committed like code: with the change it describes, or on its
   own as "Log: <title>".

Entry format (newest at the bottom):

```
## YYYY-MM-DD — Title
What was done and why. The result. The decision, if any.
Refs: commit abc1234; ../mtdswa-experiments/<topic>/
```
