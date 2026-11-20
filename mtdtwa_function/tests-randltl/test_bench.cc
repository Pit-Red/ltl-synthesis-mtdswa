#include "ltlgen.hh"
#include "ltlsynt.hh"
#include "../solve_el_aut.hh"
#include "../solve_el_aut_swa.hh"
#include "../tests-common/prepare_spec.hh"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <numeric>
#include <sstream>
#include <string>
#include <unordered_set>
#include <vector>

#include <spot/twa/twagraph.hh>
#include <spot/twaalgos/translate.hh>
#include <spot/tl/parse.hh>

// MTDSWA's pipeline on one formula, as in the TLSF runner
// (tests-tlsf/test_tlsf.cc): ltlsynt's preprocessing (simplification and
// decomposition into parts with disjoint outputs,
// tests-common/prepare_spec.hh), then each part translated and solved
// with SolveAutEL_swa, stopping at the first unrealizable part.
struct SwaRun {
    bool realizable = true;
    double simplify_ms = 0, decompose_ms = 0;
    double translate_ms = 0;      // trans.run() only, summed over the parts
    unsigned parts = 0;
    unsigned num_states = 0;      // summed over the parts translated
    std::string acceptance;       // per part translated, separated by " ; "
    SwaSolveStats st;             // summed over the parts solved
};

static SwaRun run_mtdswa(const std::string& formula,
                         const std::vector<std::string>& inputs,
                         const std::vector<std::string>& outputs,
                         bool mealy_semantics, bool simplify, bool decompose,
                         SwaTree tree)
{
    SwaRun r;
    PreparedSpec spec = prepare_spec(spot::parse_formula(formula), inputs, outputs,
                                     mealy_semantics, simplify, decompose);
    r.simplify_ms = spec.simplify_ms;
    r.decompose_ms = spec.decompose_ms;
    r.parts = spec.parts.size();

    // Turn order through the BDD variable order: Mealy registers the inputs
    // first, Moore the outputs.  The parts share the dictionary.
    spot::bdd_dict_preorder dict;
    std::unordered_set<spot::formula> come_first;
    for (const std::string& s : mealy_semantics ? inputs : outputs)
        come_first.insert(spot::formula::ap(s));
    for (SpecPart& part : spec.parts)   // traverse is not const
        part.f.traverse([&](const spot::formula& f) {
            if (f.is(spot::op::ap) && come_first.count(f))
                dict.register_proposition(f);
            return false;
        });

    spot::translator trans(dict);
    trans.set_type(spot::postprocessor::Generic);
    trans.set_pref(spot::postprocessor::Deterministic | spot::postprocessor::Complete);
    for (const SpecPart& part : spec.parts) {
        auto t0 = std::chrono::steady_clock::now();
        spot::twa_graph_ptr aut = trans.run(part.f);
        r.translate_ms += std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - t0).count();
        r.num_states += aut->num_states();
        std::ostringstream acc;
        acc << aut->get_acceptance();
        r.acceptance += (r.acceptance.empty() ? "" : " ; ") + acc.str();

        // dtwa_to_mtdswa maps the initial state to root 0: the part is
        // realizable iff state 0 is winning.
        SwaSolveStats pst;
        StateSet win = SolveAutEL_swa(aut, part.outputs, &pst, tree);
        add_swa_stats(r.st, pst);
        if (!win.count(0)) {
            r.realizable = false;
            break;
        }
    }
    return r;
}

struct BenchResult {
    std::string formula;
    unsigned num_states = 0;
    std::string acceptance;
    bool ltlsynt_realizable = false;
    bool swa_realizable = false;
    // Comparable totals (wall clock, ms, measured in-process):
    //   ltlsynt_ms = ltlsynt's own total_time (from --csv): everything from
    //                the parsed formula to the verdict, incl. translation.
    //   swa_ms     = simplification + decomposition + translation (trans.run)
    //                + SolveAutEL_swa, summed over the parts.
    // Formula parsing and process start-up are excluded on both sides.
    // (Before 2026-11, swa_ms covered SolveAutEL_swa only; such CSVs have
    // the columns ltlsynt_ms/swa_ms instead of *_total_ms.)
    double ltlsynt_ms = -1;
    double swa_ms = -1;
    double translate_ms = -1;
    double simplify_ms = 0;
    double decompose_ms = 0;
    unsigned parts = 0;
    SwaSolveStats swa;            // MTDSWA sub-timings and sizes
    LtlsyntCsv ltlsynt;           // ltlsynt sub-timings and sizes
    bool match = true;
    bool error = false;
    std::string error_msg;
};

static std::vector<std::string> split_csv(const std::string& s) {
    std::vector<std::string> tokens;
    std::istringstream iss(s);
    std::string tok;
    while (std::getline(iss, tok, ','))
        tokens.push_back(tok);
    return tokens;
}

int main(int argc, char const *argv[])
{
    // --tree=feasible|zielonka, --no-simplify and --no-decompose may appear
    // anywhere; the rest is positional.
    SwaTree tree = SwaTree::Feasible;
    bool simplify = true;
    bool decompose = true;
    std::vector<const char*> args;
    for (int i = 0; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--no-simplify") {
            simplify = false;
        } else if (a == "--no-decompose") {
            decompose = false;
        } else if (a.rfind("--tree=", 0) != 0) {
            args.push_back(argv[i]);
        } else if (a == "--tree=zielonka") {
            tree = SwaTree::Zielonka;
        } else if (a != "--tree=feasible") {
            std::cerr << "Unknown tree: " << a << "\n";
            return 1;
        }
    }
    argc = args.size();
    argv = args.data();

    if (argc < 5) {
        std::cerr << "Usage: " << argv[0]
                  << " <inputs> <outputs> <seed> <n_samples> [tree_size] [csv_output]"
                     " [--tree=feasible|zielonka] [--no-simplify]\n"
                     "                   [--no-decompose]\n"
                  << "\n"
                  << "  <inputs>      Comma-separated input APs   (e.g. r1,r2)\n"
                  << "  <outputs>     Comma-separated output APs  (e.g. g1,g2)\n"
                  << "  <seed>        Random seed for formula generation\n"
                  << "  <n_samples>   Number of random formulas to test\n"
                  << "  [tree_size]   Formula tree size (default: 100)\n"
                  << "  [csv_output]  Path for CSV results file (default: bench_results.csv)\n"
                  << "  --tree=NAME   tree the MTDSWA solver recurses over: feasible (default)\n"
                  << "                or zielonka\n"
                  << "  --no-simplify translate the formulas as given; by default they are\n"
                  << "                first simplified as ltlsynt does (--polarity,\n"
                  << "                --global-equivalence)\n"
                  << "  --no-decompose translate each formula as one; by default it is split\n"
                  << "                into parts with disjoint outputs as ltlsynt does\n"
                  << "                (--decompose), each part translated and solved on its own\n";
        return 1;
    }

    std::string ltl_input = argv[1];
    std::string ltlsynt_output = argv[2];
    int random_seed = std::stoi(argv[3]);
    int number_of_samples = std::stoi(argv[4]);
    std::string tree_size = (argc > 5) ? argv[5] : "100";
    std::string csv_path = (argc > 6) ? argv[6] : "bench_results.csv";

    std::vector<std::string> atomic_props_input = split_csv(ltl_input);
    std::vector<std::string> atomic_props_output = split_csv(ltlsynt_output);

    std::vector<std::string> atomic_props_all = atomic_props_input;
    atomic_props_all.insert(
        atomic_props_all.end(),
        atomic_props_output.begin(),
        atomic_props_output.end()
    );

    RandLtlOptions gen_opts;
    gen_opts.atomic_props = atomic_props_all;
    gen_opts.seed = random_seed;
    gen_opts.formulas = number_of_samples;
    gen_opts.tree_size = tree_size;
    gen_opts.syntax = RandLtlOptions::Syntax::Spot;
    gen_opts.full_parentheses = false;

    std::vector<std::string> formulas = generate_random_ltl(gen_opts);

    LtlSyntOptions synt_opts;
    synt_opts.inputs = atomic_props_input;
    synt_opts.outputs = atomic_props_output;
    synt_opts.realizability_only = true;
    synt_opts.algo = "acd";
    synt_opts.simplify = "no";
    synt_opts.decompose = "yes";
    synt_opts.bypass = "yes";

    std::vector<BenchResult> results;
    results.reserve(formulas.size());

    // Untimed warm-up: the first translation/solve in a process pays one-time
    // costs (first use of BDD tables and Spot's caches, page faults), which
    // would otherwise be charged to whichever formula comes first.  Note the
    // remaining asymmetry: MTDSWA runs warm in this process, while ltlsynt
    // starts a fresh process for every formula (its timer starts after
    // start-up, but its first translation is still cold), so differences
    // below about 1 ms are not meaningful.  The TLSF suite
    // (tests-tlsf/scripts/run_suite.sh) runs both sides cold.
    if (!formulas.empty()) {
        try {
            (void) run_mtdswa(formulas.front(), synt_opts.inputs, synt_opts.outputs,
                              true, simplify, decompose, tree);
        } catch (...) {
            // Ignore: the real run reports any error for this formula.
        }
    }

    int mismatches = 0;
    int errors = 0;

    for (size_t i = 0; i < formulas.size(); ++i) {
        const auto& formula = formulas[i];
        BenchResult br;
        br.formula = formula;

        std::cout << "[" << (i + 1) << "/" << formulas.size() << "] " << formula << std::flush;

        // --- Time ltlsynt (using its self-reported internal time) ---
        SynthesisResult ltlsynt_res = solve_with_ltlsynt(formula, synt_opts);
        if (ltlsynt_res.error) {
            br.error = true;
            br.error_msg = ltlsynt_res.error_msg;
            br.match = false;
            errors++;
            std::cerr << "\n  LTLSYNT ERROR: " << ltlsynt_res.error_msg << "\n";
            results.push_back(br);
            continue;
        }
        br.ltlsynt_ms = ltlsynt_res.internal_time_ms;
        br.ltlsynt_realizable = ltlsynt_res.realizable;

        br.ltlsynt = ltlsynt_res.stats;

        // --- MTDSWA: preprocessing, translation, SolveAutEL_swa, timed in parts ---
        try {
            SwaRun run = run_mtdswa(formula, synt_opts.inputs, synt_opts.outputs,
                                    true, simplify, decompose, tree);
            br.simplify_ms = run.simplify_ms;
            br.decompose_ms = run.decompose_ms;
            br.translate_ms = run.translate_ms;
            br.parts = run.parts;
            br.num_states = run.num_states;
            br.acceptance = run.acceptance;
            br.swa = run.st;
            br.swa_ms = br.simplify_ms + br.decompose_ms + br.translate_ms + br.swa.total_ms;
            br.swa_realizable = run.realizable;

            if (br.swa_realizable != br.ltlsynt_realizable) {
                br.match = false;
                mismatches++;
                std::cerr << "\n  MISMATCH: ltlsynt=" << (br.ltlsynt_realizable ? "R" : "U")
                          << " swa=" << (br.swa_realizable ? "R" : "U") << "\n";
            }
        } catch (const std::exception& e) {
            br.error = true;
            br.error_msg = e.what();
            br.swa_ms = -1;
            br.match = false;
            errors++;
            std::cerr << "\n  ERROR: " << e.what() << "\n";
        }

        double speedup = (br.swa_ms > 0 && br.ltlsynt_ms > 0) ? br.ltlsynt_ms / br.swa_ms : 0;
        std::string status_tag;
        if (!br.match) status_tag = "  *** MISMATCH ***";

        std::cout << "  states=" << br.num_states
                  << (br.parts > 1 ? "  parts=" + std::to_string(br.parts) : "")
                  << "  ltlsynt=" << std::fixed << std::setprecision(1) << br.ltlsynt_ms << "ms"
                  << "  swa=" << br.swa_ms << "ms"
                  << "  speedup=" << std::setprecision(2) << speedup << "x"
                  << status_tag
                  << "\n";

        results.push_back(br);
    }

    // --- Write CSV ---
    // Timing columns are comparable totals and their parts; see BenchResult.
    std::ofstream csv(csv_path);
    csv << "formula,num_states,parts,acceptance,ltlsynt_realizable,swa_realizable,"
        << "ltlsynt_total_ms,mtdswa_total_ms,speedup,"
        << "m_simplify_ms,m_decompose_ms,m_translate_ms,m_sbacc_ms,m_setup_ms,m_build_ms,m_graph_ms,m_tree_ms,m_solve_ms,"
        << "m_attractor_ms,"
        << "m_search_ms,"
        << "l_trans_ms,l_split_ms,l_todpa_ms,l_solve_ms,"
        << "mtdswa_roots,graph_nodes,acc_sets,tree,tree_nodes,searches,recursive_calls,"
        << "attractor_calls,attractor_evals,attractor_steps,"
        << "l_algo,l_subspecs,l_max_trans_states,l_max_game_states,"
        << "match,error,error_msg\n";
    for (const auto& r : results) {
        // Escape formula for CSV (wrap in quotes, escape inner quotes)
        std::string escaped = r.formula;
        for (size_t pos = 0; (pos = escaped.find('"', pos)) != std::string::npos; pos += 2)
            escaped.insert(pos, 1, '"');

        double speedup = (r.swa_ms > 0 && r.ltlsynt_ms > 0) ? r.ltlsynt_ms / r.swa_ms : 0;
        const SwaSolveStats& w = r.swa;
        const LtlsyntCsv& l = r.ltlsynt;
        csv << "\"" << escaped << "\","
            << r.num_states << ","
            << r.parts << ","
            << "\"" << r.acceptance << "\","
            << (r.ltlsynt_realizable ? "true" : "false") << ","
            << (r.swa_realizable ? "true" : "false") << ","
            << std::fixed << std::setprecision(3)
            << r.ltlsynt_ms << ","
            << r.swa_ms << ","
            << std::setprecision(4) << speedup << ","
            << std::setprecision(3)
            << r.simplify_ms << "," << r.decompose_ms << "," << r.translate_ms << "," << w.sbacc_ms << "," << w.setup_ms << ","
            << w.build_ms << "," << w.graph_ms << "," << w.tree_ms << "," << w.solve_ms << ","
            << w.attractor_ms << "," << w.search_ms << ","
            << l.ms("sum_trans_time") << "," << l.ms("sum_split_time") << ","
            << l.ms("sum_todpa_time") << "," << l.ms("sum_solve_time") << ","
            << w.mtdswa_roots << "," << w.graph_nodes << "," << w.acc_sets << ","
            << swa_tree_name(tree) << ","
            << w.tree_nodes << "," << w.searches << ","
            << w.recursive_calls << "," << w.attractor_calls << ","
            << w.attractor_evals << "," << w.attractor_steps << ","
            << l.get("algo") << "," << l.get("subspecs") << ","
            << l.get("max_trans_states") << "," << l.get("max_game_states") << ","
            << (r.match ? "true" : "false") << ","
            << (r.error ? "true" : "false") << ","
            << "\"" << r.error_msg << "\"\n";
    }
    csv.close();

    // --- Summary statistics ---
    std::cout << "\n========== BENCHMARK SUMMARY ==========\n";
    std::cout << "Total formulas:    " << results.size() << "\n";
    std::cout << "Mismatches:        " << mismatches << "\n";
    std::cout << "Errors:            " << errors << "\n";

    // Compute timing statistics (only for non-error results)
    std::vector<double> ltlsynt_times, swa_times, speedups;
    int realizable_count = 0;
    for (const auto& r : results) {
        if (!r.error) {
            ltlsynt_times.push_back(r.ltlsynt_ms);
            swa_times.push_back(r.swa_ms);
            if (r.swa_ms > 0)
                speedups.push_back(r.ltlsynt_ms / r.swa_ms);
        }
        if (r.ltlsynt_realizable)
            realizable_count++;
    }

    if (!ltlsynt_times.empty()) {
        auto sum = [](const std::vector<double>& v) {
            return std::accumulate(v.begin(), v.end(), 0.0);
        };
        auto median = [](std::vector<double> v) -> double {
            std::sort(v.begin(), v.end());
            size_t n = v.size();
            return (n % 2 == 0) ? (v[n/2 - 1] + v[n/2]) / 2.0 : v[n/2];
        };

        size_t n = ltlsynt_times.size();
        double ltlsynt_total = sum(ltlsynt_times);
        double swa_total = sum(swa_times);

        std::cout << std::fixed << std::setprecision(2);
        std::cout << "Realizable:        " << realizable_count << "/" << results.size() << "\n";
        std::cout << "\n--- Timing (ms, comparable: ltlsynt total_time vs. simplification + decomposition\n"
                     "    + translation + SolveAutEL_swa) ---\n";
        std::cout << "                   ltlsynt        swa\n";
        std::cout << "  Total:      " << std::setw(10) << ltlsynt_total
                  << "  " << std::setw(10) << swa_total << "\n";
        std::cout << "  Mean:       " << std::setw(10) << ltlsynt_total / n
                  << "  " << std::setw(10) << swa_total / n << "\n";
        std::cout << "  Median:     " << std::setw(10) << median(ltlsynt_times)
                  << "  " << std::setw(10) << median(swa_times) << "\n";
        std::cout << "  Min:        " << std::setw(10) << *std::min_element(ltlsynt_times.begin(), ltlsynt_times.end())
                  << "  " << std::setw(10) << *std::min_element(swa_times.begin(), swa_times.end()) << "\n";
        std::cout << "  Max:        " << std::setw(10) << *std::max_element(ltlsynt_times.begin(), ltlsynt_times.end())
                  << "  " << std::setw(10) << *std::max_element(swa_times.begin(), swa_times.end()) << "\n";

        if (!speedups.empty()) {
            std::cout << "\n--- Speedup (ltlsynt_time / swa_time) ---\n";
            std::cout << "  Mean:   " << sum(speedups) / speedups.size() << "x\n";
            std::cout << "  Median: " << median(speedups) << "x\n";
            std::cout << "  Min:    " << *std::min_element(speedups.begin(), speedups.end()) << "x\n";
            std::cout << "  Max:    " << *std::max_element(speedups.begin(), speedups.end()) << "x\n";
        }

        std::cout << "\nOverall speedup (total time): "
                  << std::setprecision(2) << ltlsynt_total / swa_total << "x\n";

        // Where the time goes, summed over all non-error formulas.
        double sf = 0, dc = 0, tr = 0, sb = 0, se = 0, bu = 0, gr = 0, zi = 0, so = 0, at = 0, sr = 0;
        double lt = 0, ls = 0, lp = 0, lv = 0;
        for (const auto& r : results) {
            if (r.error) continue;
            sf += r.simplify_ms; dc += r.decompose_ms; tr += r.translate_ms; sb += r.swa.sbacc_ms; se += r.swa.setup_ms;
            bu += r.swa.build_ms; gr += r.swa.graph_ms; zi += r.swa.tree_ms;
            so += r.swa.solve_ms;
            at += r.swa.attractor_ms; sr += r.swa.search_ms;
            auto pos = [](double x) { return x < 0 ? 0.0 : x; };
            lt += pos(r.ltlsynt.ms("sum_trans_time")); ls += pos(r.ltlsynt.ms("sum_split_time"));
            lp += pos(r.ltlsynt.ms("sum_todpa_time")); lv += pos(r.ltlsynt.ms("sum_solve_time"));
        }
        auto pct = [](double a, double b) { return b > 0 ? 100.0 * a / b : 0.0; };
        std::cout << std::setprecision(1)
                  << "\nWhere MTDSWA time goes:  simplify " << pct(sf, swa_total)
                  << "%  decompose " << pct(dc, swa_total)
                  << "%  translate " << pct(tr, swa_total)
                  << "%  sbacc " << pct(sb, swa_total) << "%  setup " << pct(se, swa_total)
                  << "%  build " << pct(bu, swa_total) << "%  graph " << pct(gr, swa_total)
                  << "%  tree " << pct(zi, swa_total)
                  << "%  solve " << pct(so, swa_total) << "% (attractors "
                  << pct(at, swa_total) << "%, children search " << pct(sr, swa_total) << "%)\n"
                  << "Where ltlsynt time goes: trans " << pct(lt, ltlsynt_total)
                  << "%  split " << pct(ls, ltlsynt_total) << "%  todpa " << pct(lp, ltlsynt_total)
                  << "%  solve " << pct(lv, ltlsynt_total) << "%  other "
                  << pct(ltlsynt_total - lt - ls - lp - lv, ltlsynt_total) << "%\n";
    }

    std::cout << "\nCSV results written to: " << csv_path << "\n";
    std::cout << "========================================\n";

    return mismatches > 0 ? 1 : 0;
}
