#!/bin/bash
# Run MTDSWA and the ltlsynt reference on one TLSF file and print one
# tab-separated result row.  Called by run_suite.sh; not meant to be used
# directly.
#
# Usage: run_one.sh RUNNER LOGDIR TIMEOUT_SECS MEM_MB NAME FILE [LTLSYNT_OPTS [TRANS_OPTS [BACKENDS [TREE [SIMPLIFY [DECOMPOSE]]]]]]
#   BACKENDS: comma-separated subset of lar,acd: also run ltlsynt's back-ends
#   (via Spot's library) on the same translated automaton, each as its own
#   process with the same limits.  Their columns are "-" when not run.
#   TREE: the tree the MTDSWA solver recurses over (tlsf_runner --tree):
#   feasible (default) or zielonka.
#   SIMPLIFY: "no" translates the formula as given (tlsf_runner
#   --no-simplify), for MTDSWA and the back-ends; by default it is first
#   simplified as ltlsynt does.
#   DECOMPOSE: "no" translates the formula as one (tlsf_runner
#   --no-decompose), for MTDSWA and the back-ends; by default it is split
#   into parts with disjoint outputs as ltlsynt does, each part translated
#   and solved on its own.  Then states, the stage times and the sizes are
#   sums over the parts (parts, max_part_states: their number and the
#   largest part's automaton, cf. l_subspecs, l_max_trans_states).
#
# The two sides run as separate processes, one after the other, each with
# the same time limit (TIMEOUT_SECS) and memory limit (MEM_MB), so that a
# slow side cannot eat the other side's budget.  Times are taken from inside
# the processes (see tlsf_runner --help): mtdswa_total_ms and
# ltlsynt_total_ms are the comparable ones.
#
# Output columns: see HEADER below (run_suite.sh prints the same header).

HEADER='file	semantics	states	mtdswa	ltlsynt	result	mtdswa_status	ltlsynt_status	expected	mtdswa_phase	m_tree	mtdswa_total_ms	ltlsynt_total_ms	m_translate_ms	m_sbacc_ms	m_setup_ms	m_build_ms	m_graph_ms	m_tree_ms	m_solve_ms	m_attractor_ms	m_search_ms	m_syfco_ms	m_parse_ms	m_simplify_ms	m_decompose_ms	l_trans_ms	l_split_ms	l_todpa_ms	l_solve_ms	mtdswa_wall_s	ltlsynt_wall_s	sbacc_states	mtdswa_roots	graph_nodes	acc_sets	tree_nodes	searches	recursive_calls	attractor_calls	attractor_evals	attractor_steps	simplify_removed	parts	max_part_states	l_algo	l_subspecs	l_max_trans_states	l_max_game_states'
for b in lar acd; do
  HEADER+=$(printf '\t%s' ${b}_verdict ${b}_status ${b}_same_aut ${b}_total_ms ${b}_solver_ms \
            ${b}_paritize_ms ${b}_split_ms ${b}_solve_ms ${b}_parity_states ${b}_parity_colors \
            ${b}_game_states ${b}_game_colors)
done
if [ "${1:-}" = "--header" ]; then printf '%s\n' "$HEADER"; exit 0; fi

RUNNER=$1; LOGDIR=$2; TMO=$3; MEM_MB=$4; name=$5; f=$6; LOPTS=${7:-}; TOPTS=${8:-}; BACKENDS=${9:-}; TREE=${10:-}; SIMPLIFY=${11:-}; DECOMPOSE=${12:-}
NOSIMP=; [ "$SIMPLIFY" = no ] && NOSIMP=--no-simplify
NODEC=; [ "$DECOMPOSE" = no ] && NODEC=--no-decompose

base=$LOGDIR/$(printf '%s' "$name" | sed 's|/|__|g')
mlog=$base.mtdswa.log
llog=$base.ltlsynt.log
now() { date +%s.%N; }

# --- MTDSWA side ---------------------------------------------------------
t0=$(now)
( ulimit -v $((MEM_MB * 1024))
  timeout "$TMO" "$RUNNER" "$f" --no-ltlsynt ${TOPTS:+"--trans-opts=$TOPTS"} \
      ${TREE:+"--tree=$TREE"} $NOSIMP $NODEC ) > "$mlog" 2>&1
mrc=$?
mwall=$(echo "$(now) - $t0" | bc)

# --- ltlsynt side --------------------------------------------------------
# ltlsynt itself is limited to TMO by tlsf_runner; the outer limit is only
# a safety net for syfco.
t0=$(now)
( ulimit -v $((MEM_MB * 1024))
  timeout $((TMO + 15)) "$RUNNER" "$f" --ltlsynt-only --ltlsynt-timeout="$TMO" \
      ${LOPTS:+"--ltlsynt-opts=$LOPTS"} ) > "$llog" 2>&1
lrc=$?
lwall=$(echo "$(now) - $t0" | bc)

# --- Extract -------------------------------------------------------------
# The last value of a key: with several parts, tlsf_runner prints running
# totals after each step.
val() { local v; v=$(grep "^$2: " "$1" | tail -n 1 | sed "s/^$2: //"); printf '%s' "${v:--}"; }
sem=$(grep -m1 '^Semantics: ' "$mlog" | sed 's/^Semantics: //; s/ (.*//')
[ -z "$sem" ] && sem=$(grep -m1 '^Semantics: ' "$llog" | sed 's/^Semantics: //; s/ (.*//')
states=$(val "$mlog" stat.mtdswa.aut_states)
swa=$(grep -m1 '^Realizable (mtdswa): ' "$mlog" | sed 's/.*: //')
ref=$(grep -m1 '^Realizable (ltlsynt): ' "$llog" | sed 's/.*: //')
expected=$(grep -m1 -i '^//STATUS *:' "$f" | sed 's/.*: *//' | tr -d '[:space:]')

# How far MTDSWA got (useful for runs that did not finish).
if [ -n "$swa" ]; then mphase=done
elif grep -q '^Solving with MTDSWA' "$mlog"; then mphase=solve
elif grep -q '^Translating' "$mlog"; then mphase=translate
else mphase=syfco; fi

# Status of each side: ok / timeout / memout / error / crash.
side_status() {   # $1 = exit code, $2 = log, $3 = verdict-ok flag
  if [ "$3" = 1 ]; then echo ok; return; fi
  case $1 in
    124) echo timeout; return ;;
    134|137|139) echo crash; return ;;
  esac
  if grep -q 'Realizable (ltlsynt): TIMEOUT' "$2"; then echo timeout
  elif grep -q 'bad_alloc' "$2"; then echo memout
  else echo error; fi
}
mok=0; [ -n "$swa" ] && mok=1
lok=0; case $ref in REALIZABLE|UNREALIZABLE) lok=1 ;; esac
mstat=$(side_status $mrc "$mlog" $mok)
lstat=$(side_status $lrc "$llog" $lok)

if [ $mok = 1 ] && [ $lok = 1 ]; then
  if { [ "$swa" = Yes ] && [ "$ref" = REALIZABLE ]; } ||
     { [ "$swa" = No ] && [ "$ref" = UNREALIZABLE ]; }; then res=MATCH; else res=MISMATCH; fi
else
  res=INCONCLUSIVE
fi

row=(
  "$name" "${sem:--}" "${states:--}" "${swa:--}" "${ref:--}" "$res" "$mstat" "$lstat"
  "${expected:--}" "$mphase" "${TREE:-feasible}"
  "$(val "$mlog" time.mtdswa.total_ms)" "$(val "$llog" time.ltlsynt.total_ms)"
  "$(val "$mlog" time.mtdswa.translate_ms)" "$(val "$mlog" time.mtdswa.sbacc_ms)"
  "$(val "$mlog" time.mtdswa.setup_ms)" "$(val "$mlog" time.mtdswa.build_ms)"
  "$(val "$mlog" time.mtdswa.graph_ms)"
  "$(val "$mlog" time.mtdswa.tree_ms)" "$(val "$mlog" time.mtdswa.solve_ms)"
  "$(val "$mlog" time.mtdswa.attractor_ms)" "$(val "$mlog" time.mtdswa.search_ms)"
  "$(val "$mlog" time.mtdswa.syfco_ms)"
  "$(val "$mlog" time.mtdswa.parse_ms)" "$(val "$mlog" time.mtdswa.simplify_ms)"
  "$(val "$mlog" time.mtdswa.decompose_ms)"
  "$(val "$llog" time.ltlsynt.trans_ms)" "$(val "$llog" time.ltlsynt.split_ms)"
  "$(val "$llog" time.ltlsynt.todpa_ms)" "$(val "$llog" time.ltlsynt.solve_ms)"
  "$(printf '%.3f' "$mwall")" "$(printf '%.3f' "$lwall")"
  "$(val "$mlog" stat.mtdswa.sbacc_states)" "$(val "$mlog" stat.mtdswa.mtdswa_roots)"
  "$(val "$mlog" stat.mtdswa.graph_nodes)"
  "$(val "$mlog" stat.mtdswa.acc_sets)" "$(val "$mlog" stat.mtdswa.tree_nodes)"
  "$(val "$mlog" stat.mtdswa.searches)"
  "$(val "$mlog" stat.mtdswa.recursive_calls)" "$(val "$mlog" stat.mtdswa.attractor_calls)"
  "$(val "$mlog" stat.mtdswa.attractor_evals)" "$(val "$mlog" stat.mtdswa.attractor_steps)"
  "$(val "$mlog" stat.mtdswa.simplify_removed)"
  "$(val "$mlog" stat.mtdswa.parts)" "$(val "$mlog" stat.mtdswa.max_part_states)"
  "$(val "$llog" stat.ltlsynt.algo)" "$(val "$llog" stat.ltlsynt.subspecs)"
  "$(val "$llog" stat.ltlsynt.max_trans_states)" "$(val "$llog" stat.ltlsynt.max_game_states)"
)
# --- Optional back-ends on the same automaton ---------------------------
# One stat.aut.* line per part translated.
aut_id() { local k; for k in states edges colors; do grep "^stat.aut.$k: " "$1" | sed 's/.*: //' | paste -sd, -; done | paste -sd/ -; }
for b in lar acd; do
  case ",$BACKENDS," in
    *",$b,"*) ;;
    *) for i in $(seq 12); do row+=("-"); done; continue ;;
  esac
  blog=$base.$b.log
  ( ulimit -v $((MEM_MB * 1024))
    timeout "$TMO" "$RUNNER" "$f" --backend=$b ${TOPTS:+"--trans-opts=$TOPTS"} $NOSIMP $NODEC ) > "$blog" 2>&1
  brc=$?
  bv=$(grep -m1 "^Realizable ($b): " "$blog" | sed 's/.*: //')
  if grep -q "^Backend $b: not applicable" "$blog"; then bstat=n/a
  else bok=0; [ -n "$bv" ] && bok=1; bstat=$(side_status $brc "$blog" $bok); fi
  # Same automaton as the MTDSWA run?  (Only known if both got that far;
  # with several parts, the same automaton for every part, so both runs
  # must have got equally far.)
  same=-
  if grep -q '^stat.aut.states' "$mlog" && grep -q '^stat.aut.states' "$blog"; then
    [ "$(aut_id "$mlog")" = "$(aut_id "$blog")" ] && same=yes || same=no
  fi
  row+=("${bv:--}" "$bstat" "$same"
        "$(val "$blog" time.$b.total_ms)" "$(val "$blog" time.$b.solver_ms)"
        "$(val "$blog" time.$b.paritize_ms)" "$(val "$blog" time.$b.split_ms)"
        "$(val "$blog" time.$b.solve_ms)"
        "$(val "$blog" stat.$b.parity_states)" "$(val "$blog" stat.$b.parity_colors)"
        "$(val "$blog" stat.$b.game_states)" "$(val "$blog" stat.$b.game_colors)")
done

( IFS=$'\t'; printf '%s\n' "${row[*]}" )
