#!/bin/bash
# Run MTDSWA and the ltlsynt reference on many TLSF files, in parallel, each
# side under the same time and memory limit, and summarize correctness,
# timing, and where the time is spent.
#
# Usage: run_suite.sh [-j JOBS] [-t SECS] [-m MB] [-o OUTDIR] [-L OPTS] [-T OPTS] [-B LIST] [-z TREE] [-S] [-D] [-r] PATH...
#   PATH     .tlsf files or directories (searched recursively)
#   -j JOBS  files processed in parallel (default 4).  Keep JOBS * MB below
#            the RAM size.  For timing comparisons keep JOBS well below the
#            number of cores: both sides of a file run in the same slot.
#   -t SECS  time limit per side (default 120)
#   -m MB    virtual memory limit per side (default 2500)
#   -o DIR   output directory (default tlsf_results); gets results.tsv,
#            summary.txt and logs/<file>.{mtdswa,ltlsynt}.log
#   -L OPTS  extra ltlsynt options, e.g. -L '--algo=acd'
#   -T OPTS  Spot translator options for MTDSWA (and -B back-ends), e.g.
#            -T 'simul=0,tls-impl=1,wdba-minimize=2' (ltlsynt's settings;
#            default: Spot's defaults)
#   -B LIST  also run ltlsynt's back-ends (lar, acd; comma-separated) via
#            Spot's library on the same automaton as MTDSWA, each as its own
#            process with the same limits; compares the game parts directly.
#            Mealy specs only.
#   -z TREE  tree the MTDSWA solver recurses over: feasible (default) or
#            zielonka
#   -S       translate the formulas as given (MTDSWA and -B back-ends); by
#            default they are first simplified as ltlsynt does (--polarity,
#            --global-equivalence)
#   -D       translate each formula as one (MTDSWA and -B back-ends); by
#            default it is split into parts with disjoint outputs as ltlsynt
#            does (--decompose), each part translated and solved on its own
#   -r       require every file to MATCH (for sanity suites): timeouts and
#            inconclusive results also count as failures
#
# Exit code: 0 = no failures, 1 = a MISMATCH with ltlsynt, an MTDSWA
# verdict that contradicts the file's //STATUS tag, or (with -r) any file
# that did not MATCH.
#
# Environment: TLSF_RUNNER overrides the path of the tlsf_runner binary.

set -u
here=$(cd "$(dirname "$0")" && pwd)
RUNNER=${TLSF_RUNNER:-$here/../../tlsf_runner}
JOBS=4; TMO=120; MEM=2500; OUT=tlsf_results; REQUIRE_ALL=0; LOPTS=""; TOPTS=""; BACKENDS=""; TREE=""; SIMPLIFY=""; DECOMPOSE=""

usage() { sed -n '2,38p' "$0" | sed 's/^# \{0,1\}//'; exit 2; }
while getopts "j:t:m:o:L:T:B:z:SDrh" opt; do
  case $opt in
    j) JOBS=$OPTARG ;; t) TMO=$OPTARG ;; m) MEM=$OPTARG ;;
    o) OUT=$OPTARG ;; L) LOPTS=$OPTARG ;; T) TOPTS=$OPTARG ;; B) BACKENDS=$OPTARG ;; z) TREE=$OPTARG ;; S) SIMPLIFY=no ;; D) DECOMPOSE=no ;;
    r) REQUIRE_ALL=1 ;; *) usage ;;
  esac
done
shift $((OPTIND - 1))
[ $# -ge 1 ] || usage
[ -x "$RUNNER" ] || { echo "tlsf_runner not found at $RUNNER (run 'make tlsf_runner')" >&2; exit 2; }

mkdir -p "$OUT/logs"
results=$OUT/results.tsv
bash "$here/run_one.sh" --header > "$results"

# Build "NAME<TAB>FILE" pairs, NAME without .tlsf.  For a directory
# argument, NAME is the path relative to it.  For file arguments, NAME is the
# path relative to the longest directory common to all file arguments, so
# that same-named files from different folders do not collide.
list=$(mktemp)
trap 'rm -f "$list"' EXIT
common=$(for p in "$@"; do [ -f "$p" ] && printf '%s\n' "$(dirname "$p")"; done |
  awk 'NR == 1 { c = $0; next }
       { while (c != "" && index($0 "/", c "/") != 1) { if (!sub("/[^/]*$", "", c)) c = "" } }
       END { print c }')
for p in "$@"; do
  if [ -d "$p" ]; then
    find "$p" -name '*.tlsf' -type f | sort | while IFS= read -r f; do
      n=${f#"${p%/}"/}; printf '%s\t%s\n' "${n%.tlsf}" "$f"
    done
  elif [ -f "$p" ]; then
    n=$p; [ -n "$common" ] && [ "$common" != . ] && n=${p#"$common"/}
    printf '%s\t%s\n' "${n%.tlsf}" "$p"
  else
    echo "warning: skipping $p (not a file or directory)" >&2
  fi
done > "$list"
total=$(wc -l < "$list")
echo "Running $total files, $JOBS in parallel, ${TMO}s / ${MEM}MB per side${LOPTS:+, ltlsynt $LOPTS}${TOPTS:+, translator $TOPTS}${BACKENDS:+, back-ends $BACKENDS}${TREE:+, tree $TREE}${SIMPLIFY:+, formulas not simplified}${DECOMPOSE:+, formulas not decomposed} -> $OUT"

# Simple job pool; each job appends one row (short appends are atomic).
while IFS=$'\t' read -r name file; do
  while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do wait -n; done
  bash "$here/run_one.sh" "$RUNNER" "$OUT/logs" "$TMO" "$MEM" "$name" "$file" "$LOPTS" "$TOPTS" "$BACKENDS" "$TREE" "$SIMPLIFY" "$DECOMPOSE" >> "$results" &
done < "$list"
wait

# Summary.  Columns are looked up by name (header of results.tsv).
awk -F'\t' -v total="$total" '
NR == 1 { for (i = 1; i <= NF; i++) c[$i] = i; next }
function v(name) { return $(c[name]) }
function num(name) { x = v(name); return (x == "-" || x == "") ? -1 : x + 0 }
function pos(name) { x = num(name); return x < 0 ? 0 : x }   # missing -> 0
{
  res[v("result")]++
  ms[v("mtdswa_status")]++
  ls[v("ltlsynt_status")]++
  if (v("mtdswa_status") != "ok") phase[v("mtdswa_phase")]++
  mok = v("mtdswa_status") == "ok"; lok = v("ltlsynt_status") == "ok"
  if (mok && lok) both++; else if (mok) only_m++; else if (lok) only_l++; else neither++
  if (v("result") == "MISMATCH")
    mism = mism sprintf("  %s  mtdswa=%s  ltlsynt=%s\n", v("file"), v("mtdswa"), v("ltlsynt"))
  # Back-ends on the same automaton (columns are "-" when not run).
  for (bi = 1; bi <= 2; bi++) {
    b = bi == 1 ? "lar" : "acd"
    bs = v(b "_status"); if (bs == "-" || bs == "") continue
    bused[b] = 1; bstat[b, bs]++
    bvd = v(b "_verdict")
    if (mok && (bvd == "Yes" || bvd == "No") && bvd != v("mtdswa"))
      bdis = bdis sprintf("  %s  mtdswa=%s  %s=%s  same_aut=%s\n", v("file"), v("mtdswa"), b, bvd, v(b "_same_aut"))
    if (mok && bs == "ok" && v(b "_same_aut") == "yes") {
      ms_ = pos("m_sbacc_ms") + pos("m_setup_ms") + pos("m_build_ms") + pos("m_graph_ms") + pos("m_tree_ms") + pos("m_solve_ms")
      bs_ = pos(b "_solver_ms")
      bn[b]++; bsm[b] += ms_; bsb[b] += bs_
      blr[b] += log((ms_ < 0.01 ? 0.01 : ms_) / (bs_ < 0.01 ? 0.01 : bs_))
      if (ms_ < bs_) bmf[b]++
      bpar[b] += pos(b "_paritize_ms"); bspl[b] += pos(b "_split_ms"); bsol[b] += pos(b "_solve_ms")
      mbuild[b] += pos("m_build_ms") + pos("m_sbacc_ms")
      bst_m[b] += pos("mtdswa_roots"); bst_g[b] += pos(b "_game_states")
      bslr[b] += log((pos("mtdswa_roots") < 1 ? 1 : pos("mtdswa_roots")) / (pos(b "_game_states") < 1 ? 1 : pos(b "_game_states")))
    }
    if (mok && bs != "ok" && bs != "n/a") bonly_m[b]++
    if (!mok && bs == "ok") bonly_b[b]++
  }
  e = v("expected")
  if (e != "-" && (v("mtdswa") == "Yes" || v("mtdswa") == "No")) {
    got = v("mtdswa") == "Yes" ? "realizable" : "unrealizable"
    if (got == e) agree++
    else { disagree++; bad = bad sprintf("  %s  mtdswa=%s  expected=%s\n", v("file"), got, e) }
  }
  if (mok && lok && num("mtdswa_total_ms") >= 0 && num("ltlsynt_total_ms") >= 0) {
    m = num("mtdswa_total_ms"); l = num("ltlsynt_total_ms")
    # Floor at 0.01 ms: some tiny instances report 0 (bypassed by ltlsynt).
    mm = m < 0.01 ? 0.01 : m; ll = l < 0.01 ? 0.01 : l
    n++; sm += m; sl += l; lr += log(mm / ll)
    if (m < l) mfast++; else lfast++
    if (m >= 100 || l >= 100) { nb++; smb += m; slb += l; lrb += log(mm / ll); if (m < l) mfastb++ }
    # The two parts separately: translation, and the game part after it.
    mtr = pos("m_translate_ms"); ltr = pos("l_trans_ms")
    mg = pos("m_sbacc_ms") + pos("m_setup_ms") + pos("m_build_ms") + pos("m_graph_ms") + pos("m_tree_ms") + pos("m_solve_ms")
    lg = pos("l_split_ms") + pos("l_todpa_ms") + pos("l_solve_ms")
    smt += mtr; slt += ltr; smg += mg; slg += lg
    lrt += log((mtr < 0.01 ? 0.01 : mtr) / (ltr < 0.01 ? 0.01 : ltr))
    lrg += log((mg < 0.01 ? 0.01 : mg) / (lg < 0.01 ? 0.01 : lg))
  }
  if (mok) {
    nm++
    mt["simplify"] += pos("m_simplify_ms"); mt["decompose"] += pos("m_decompose_ms")
    mt["translate"] += pos("m_translate_ms"); mt["sbacc"] += pos("m_sbacc_ms")
    mt["setup"] += pos("m_setup_ms"); mt["build"] += pos("m_build_ms"); mt["graph"] += pos("m_graph_ms")
    mt["tree"] += pos("m_tree_ms"); mt["solve"] += pos("m_solve_ms")
    mt["attractor"] += pos("m_attractor_ms"); mt["search"] += pos("m_search_ms"); mtot += pos("mtdswa_total_ms")
  }
  if (lok && num("ltlsynt_total_ms") >= 0) {
    nl++
    lt["trans"] += pos("l_trans_ms"); lt["split"] += pos("l_split_ms")
    lt["todpa"] += pos("l_todpa_ms"); lt["solve"] += pos("l_solve_ms")
    ltot += pos("ltlsynt_total_ms")
  }
}
function pct(a, b) { return b > 0 ? 100 * a / b : 0 }
function dur(ms) { return ms >= 1000 ? sprintf("%.1f s", ms / 1000) : sprintf("%.1f ms", ms) }
END {
  printf "Files: %d\n", total
  printf "Results:"; for (k in res) printf "  %s=%d", k, res[k]; printf "\n"
  printf "MTDSWA status: "; for (k in ms) printf "  %s=%d", k, ms[k]; printf "\n"
  printf "ltlsynt status:"; for (k in ls) printf "  %s=%d", k, ls[k]; printf "\n"
  printf "MTDSWA unfinished, by phase reached:"; for (k in phase) printf "  %s=%d", k, phase[k]; printf "\n"
  printf "Solved within limits: both=%d  only MTDSWA=%d  only ltlsynt=%d  neither=%d\n",
         both, only_m, only_l, neither
  printf "MISMATCH with ltlsynt:\n%s", mism
  printf "MTDSWA vs //STATUS tag: agree=%d  disagree=%d\n%s", agree, disagree, bad

  printf "\nTiming (comparable totals, wall clock, in-process; files both sides solved)\n"
  if (n > 0) {
    printf "  all files (%d):  MTDSWA %s, ltlsynt %s;  MTDSWA/ltlsynt geo-mean ratio %.2f;  MTDSWA faster on %d, ltlsynt on %d\n",
           n, dur(sm), dur(sl), exp(lr / n), mfast, lfast
  }
  if (n > 0) {
    printf "  translation only:  MTDSWA %s, ltlsynt %s;  geo-mean ratio %.2f\n", dur(smt), dur(slt), exp(lrt / n)
    printf "  game part only:    MTDSWA %s, ltlsynt %s;  geo-mean ratio %.2f   (MTDSWA: sbacc..solve; ltlsynt: split+todpa+solve)\n",
           dur(smg), dur(slg), exp(lrg / n)
  }
  if (nb > 0) {
    printf "  files where either side took >= 100 ms (%d):  MTDSWA %s, ltlsynt %s;  geo-mean ratio %.2f;  MTDSWA faster on %d\n",
           nb, dur(smb), dur(slb), exp(lrb / nb), mfastb
  }
  for (b in bused) {
    printf "\nBack-end %s on the same automaton (Spot library, Mealy only):\n", toupper(b)
    printf "  status:"; for (k in bstat) { split(k, kk, SUBSEP); if (kk[1] == b) printf "  %s=%d", kk[2], bstat[k] }; printf "\n"
    printf "  solved only by MTDSWA: %d   only by %s: %d\n", bonly_m[b], toupper(b), bonly_b[b]
    if (bn[b] > 0) {
      printf "  game part (%d files): MTDSWA %s vs %s %s;  geo-mean ratio MTDSWA/%s %.2f;  MTDSWA faster on %d\n",
        bn[b], dur(bsm[b]), toupper(b), dur(bsb[b]), toupper(b), exp(blr[b] / bn[b]), bmf[b]
      printf "    MTDSWA: sbacc+MTBDD conversion %s of %s;  %s: paritize %s, split %s, solve %s\n",
        dur(mbuild[b]), dur(bsm[b]), toupper(b), dur(bpar[b]), dur(bspl[b]), dur(bsol[b])
      printf "  game size: MTDSWA states %d vs %s game states %d;  geo-mean ratio %.2f\n",
        bst_m[b], toupper(b), bst_g[b], exp(bslr[b] / bn[b])
    }
  }
  if (bdis != "") printf "\nBACK-END DISAGREES WITH MTDSWA:\n%s", bdis
  if (nm > 0 && mtot > 0) {
    printf "\nWhere MTDSWA time goes (%d solved files, total %s):\n", nm, dur(mtot)
    printf "  simplify %5.1f%%  decompose %5.1f%%  translate %5.1f%%  sbacc %5.1f%%  setup %5.1f%%  build %5.1f%%  graph %5.1f%%  tree %5.1f%%  solve %5.1f%% (attractors %5.1f%%, children search %5.1f%%)\n",
      pct(mt["simplify"], mtot), pct(mt["decompose"], mtot), pct(mt["translate"], mtot), pct(mt["sbacc"], mtot), pct(mt["setup"], mtot),
      pct(mt["build"], mtot), pct(mt["graph"], mtot), pct(mt["tree"], mtot), pct(mt["solve"], mtot), pct(mt["attractor"], mtot),
      pct(mt["search"], mtot)
  }
  if (nl > 0 && ltot > 0) {
    other = ltot - lt["trans"] - lt["split"] - lt["todpa"] - lt["solve"]
    printf "Where ltlsynt time goes (%d solved files, total %s):\n", nl, dur(ltot)
    printf "  trans %5.1f%%  split %5.1f%%  todpa %5.1f%%  solve %5.1f%%  other (simplify/decompose/bypass) %5.1f%%\n",
      pct(lt["trans"], ltot), pct(lt["split"], ltot), pct(lt["todpa"], ltot), pct(lt["solve"], ltot), pct(other, ltot)
  }
}' "$results" | tee "$OUT/summary.txt"

fail=0
col() { head -1 "$results" | tr '\t' '\n' | grep -nx "$1" | cut -d: -f1; }
cr=$(col result); cm=$(col mtdswa); ce=$(col expected)
tail -n +2 "$results" | awk -F'\t' -v r=$cr '$r=="MISMATCH"' | grep -q . && fail=1
tail -n +2 "$results" | awk -F'\t' -v m=$cm -v e=$ce '$e!="-" && ($m=="Yes"||$m=="No") &&
    (($m=="Yes") ? "realizable" : "unrealizable") != $e' | grep -q . && fail=1
grep -q '^BACK-END DISAGREES' "$OUT/summary.txt" && fail=1
if [ $REQUIRE_ALL -eq 1 ]; then
  tail -n +2 "$results" | awk -F'\t' -v r=$cr '$r!="MATCH"' | grep -q . && fail=1
fi
[ $fail -eq 0 ] && echo "PASS" || echo "FAIL"
exit $fail
