# LOG

A short record of what was done in this project: code changes, experiments
and their results, bugs found, and decisions. Append-only; the rules are in
AGENTS.md.

## 2026-05-22 — Initial code (Pietro Rosso)
An Emerson-Lei game solver for LTL synthesis on automata represented with
MTBDDs, recursing over Spot's Zielonka tree, in two versions:
transition-based (SolveAutEL, MTDTWA) and state-based (SolveAutEL_swa,
MTDSWA, added because MTDTWA collapses accepting sinks into bddtrue).
Random-formula and TLSF runners, benchmark results.
Refs: commits ca36651 … 2baa68a.

## 2026-11-09 — TLSF runners on MTDSWA; the plan
Builds against a Spot install prefix. The TLSF runners use MTDSWA, print a
verdict and compare it with ltlsynt; TLSF sanity specs and suite scripts.
Decision: use MTDSWA only; MTDTWA gave wrong verdicts on 8 of 20 random
Mealy formulas, MTDSWA on none. Plan: (1) timing against ltlsynt, (2) fix
or retire MTDTWA, (3) report an ltlsynt bug, (4) optimize MTDSWA,
(5) strategy extraction.
Refs: commits d22442e, 609e0f2, 7385294, bd7f806.

## 2026-11-10 — Comparable timing against ltlsynt
run_suite.sh runs MTDSWA and ltlsynt as separate processes with the same
limits and records the time of each phase. ltlsynt's back-ends (lar, acd)
can also run on MTDSWA's own automaton, so the game parts are compared
directly.
Refs: commits 0f5a573, d318e97.

## 2026-11-10 — Empty-trap shortcut
93.5% of the recursive calls started with an empty trap and only passed W
down their subtree; they now return W at once. Same verdicts; solver time
210.7 → 93.8 s on a 60-file sample.
Refs: commit cf549cc.

## 2026-11-19 — Full SYNTCOMP run at 1efcc57
959 files: 828 solved by both, all matching ltlsynt and the files' STATUS
tags; 23 solved only by ltlsynt (translation limits; sbacc runs out of
memory on robot-to-target-charging), none only by MTDSWA. Game part on the
same automaton: MTDSWA 27.2 s, ACD 48.5 s, LAR 147.6 s. Whole pipeline
764.9 vs 555.9 s; the gap is translation without ltlsynt's simplification
and decomposition.
Refs: ../mtdswa-experiments/ltlsynt-syntcomp-1efcc57/

## 2026-11-20 — Two ltlsynt 2.15.1 bugs
With the default algorithm (lar), ltlsynt's strategy for the Moore variant
of SYNTCOMP's reversible-lane-u is rejected by its own --verify. With
decomposition, ltlsynt answers UNREALIZABLE on LedMatrix, which is
realizable (a part that becomes an obligation only after simplification is
solved with the outputs ordered before the inputs); minimal reproducer
found. Whether to report them to the Spot developers is open.
Refs: ../mtdswa-experiments/decompose-44/README.md

## 2026-11-26 — Feasible tree
The children of a color set are the maximal color sets of opposite
polarity that cyclic SCCs of the current trap realize, computed during
solving, instead of the Zielonka tree of the acceptance condition. A bug
found in review (an SCC that came back whole was skipped) led to splitting
each SCC by the maximal subsets of its own colors, as Spot's ACD does.
make tree-check compares with the Zielonka tree on random automata.
61 timing files: tree + solve 146.9 → 6.0 s, same verdicts.
Refs: commits 7feb56e, ec69cc3; ../mtdswa-experiments/feasible-tree/

## 2026-12-04 — Attractors on one explicit MTBDD graph
The MTBDDs of all states form one graph, built in one traversal. An
attractor evaluates the undecided states top-down with short-circuiting and
re-checks only the parents of what has just been won, starting from the
part of the seed that is not already closed. The same graph gives the
feasible tree its successor lists. Pushed after a review in rounds
(A1–A20). 61 timing files, first version: attractors 4.4 → 2.2 s.
Refs: commit 31eefdc; ../mtdswa-experiments/attractor/

## 2026-12-08 — Sets of states as bitsets
Inside the solver, sets of states are bitsets (StateBits) instead of hash
sets. 61 timing files: attractors 2.19 → 0.66 s, solve 5.2 → 1.5 s.
boost::dynamic_bitset was no faster (0.95–1.04×), so no new dependency.
The default build defines NDEBUG.
Refs: commit 055802d; ../mtdswa-experiments/bitset-compare/

## 2026-12-08 — Runners simplify and decompose as ltlsynt does
In the harness only, not the solver: Spot's realizability_simplifier, then
splitting into parts with disjoint outputs, each solved on its own. On the
41 files ltlsynt decomposes: 171.6 → 4.6 s (ltlsynt 4.6 s). Decision: no
work on sbacc or the translation, since Spot will provide a direct
translation to MTBDDs.
Refs: commits 2719a02, 56cf67b; ../mtdswa-experiments/simplify-61/,
../mtdswa-experiments/decompose-44/

## 2026-12-08 — Cleanups
The trace says "W grew" instead of "W shrunk!" (W only grows); unused
globals removed.
Refs: commits ba4599c, a67f553.

## 2026-12-10 — Full SYNTCOMP run at a67f553
959 files: 844 solved by both; 10 only by ltlsynt (8 × robot-to-target-
charging: sbacc runs out of memory; 2 × Morning2s: translation runs out of
memory), none only by MTDSWA; 16 more solved than at 1efcc57, none fewer.
//STATUS tags: 330 agree, 0 disagree. Decision: comparisons with ltlsynt
leave out the files where ltlsynt solves some or all parts by obligation
synthesis or its bypass (199 of the 844, among them LedMatrix with
ltlsynt's bug); they stay in the suite. The other 645 files all match.
Over the whole pipeline the two are comparable: translation takes most of
the time on both sides. In the game part MTDSWA builds its game faster
than the parity-game pipelines but solves it more slowly.

| 645 files                      | MTDSWA  | ltlsynt | ACD     | LAR     |
|--------------------------------|---------|---------|---------|---------|
| Translation                    | 451.2 s | 465.4 s | –       | –       |
| Building the game              | 46.9 s  | 149.1 s | 74.1 s  | 146.7 s |
| Solving the game               | 4.5 s   | 7.2 s   | 1.6 s   | 7.0 s   |
| Game part                      | 51.4 s  | 156.3 s | 75.7 s  | 153.7 s |
| Whole pipeline                 | 502.6 s | 622.4 s | –       | –       |
| Geo-mean MTDSWA/other: build   |         | 0.40    | 0.42    | 0.38    |
| Geo-mean MTDSWA/other: solve   |         | 2.51    | 4.46    | 3.60    |
| Geo-mean MTDSWA/other: game    |         | 0.58    | 0.62    | 0.57    |
| Geo-mean MTDSWA/other: whole   |         | 0.95    | –       | –       |
| MTDSWA's game part faster on   |         | 454     | 463     | 470     |

ACD and LAR are ltlsynt's back-ends run on MTDSWA's automaton (644 Mealy
files). Building: for MTDSWA sbacc and building the MTDSWA, for the others
paritizing and splitting. Solving: for MTDSWA the graph, the tree and the
solver, for the others the parity game solver.

| Whole pipeline, slower side | Files | MTDSWA faster on | MTDSWA  | ltlsynt | Geo-mean |
|-----------------------------|-------|------------------|---------|---------|----------|
| under 10 ms                 | 253   | 117              | 0.89 s  | 0.91 s  | 1.00     |
| 10–100 ms                   | 285   | 178              | 8.2 s   | 9.0 s   | 0.94     |
| 100 ms–1 s                  | 58    | 40               | 14.2 s  | 15.7 s  | 0.89     |
| 1–10 s                      | 33    | 24               | 76.3 s  | 86.5 s  | 0.88     |
| 10 s or more                | 16    | 10               | 403.0 s | 510.3 s | 0.71     |
| All                         | 645   | 369              | 502.6 s | 622.4 s | 0.95     |

Refs: ../mtdswa-experiments/ltlsynt-syntcomp-a67f553/ (FINDINGS.md,
compare_ltlsynt.py, per_file_645.tsv)

## 2026-12-15 — Spot 2.17.1: the ltlsynt bugs that remain
Spot updated to 2.17.1, the latest release. Two ltlsynt bugs remain, both
on reversible-lane-u_pb_0_pe_ with SEMANTICS changed to Moore, which MTDSWA
answers unrealizable. Converted to Mealy by syfco, it gets REALIZABLE from
--algo=lar, whose own --verify rejects the strategy; acd (now the default)
and sd answer UNREALIZABLE. Solved as a Moore game (--semantics=Moore, new
in Spot 2.16), it gets REALIZABLE from --algo=sd, which crashes when it
builds a strategy; lar and acd answer UNREALIZABLE.
Refs: ../mtdswa-experiments/spot-2.17.1/

## 2026-12-16 — The two ltlsynt bugs reported to Spot
The two bugs of the 2026-12-15 entry, reduced to small formulas and
reported as Spot issues #682 (lar) and #683 (sd). lar: (!d & GFd &
G(x -> !b) & G(y -> !Xc) & G(b | Xc | Xa) & (GFb -> GFc)) -> (GXa & GF!x &
GF!y), ins a,b,c,d, outs x,y; the game lar builds is already wrong. sd
with --semantics=Moore: GF(x <-> b), ins b, outs x. The crash shows only
on the full file, attached to #683.
Refs: https://gitlab.lre.epita.fr/spot/spot/-/work_items/682 and 683;
../mtdswa-experiments/spot-2.17.1/minimize/
