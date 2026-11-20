#include "extract_tlsf_info.hh"
#include "../solve_el_aut_swa.hh"
#include "../tests-common/prepare_spec.hh"
#include <spot/tl/parse.hh>
#include <spot/twaalgos/dot.hh>
#include <spot/twaalgos/translate.hh>
#include <spot/twaalgos/zlktree.hh>
#include <spot/misc/optionmap.hh>
#include <spot/twaalgos/game.hh>
#include <spot/twaalgos/parity.hh>
#include <spot/twaalgos/synthesis.hh>
#include <spot/twaalgos/toparity.hh>
#include <algorithm>
#include <spot/twaalgos/dot.hh>
#include <iostream>
#include <fstream>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <regex>
#include <string>
#include <unordered_set>
#include <chrono>
#include <iomanip>

// bool extract_status_from_tlsf_file(const std::string& path) {
//     std::ifstream in(path);
//     if (!in) return false;

//     std::string line;
//     std::regex status_re(R"(^\s*//\s*STATUS\s*:\s*(.+?)\s*$)", std::regex::icase);

//     while (std::getline(in, line)) {
//         std::smatch m;
//         if (std::regex_match(line, m, status_re)) {
//             return m[1].str().compare("realizable") == 0;
//         }
//     }

//     return false;
// }

// Writes img/zl_tree.png (Zielonka tree of the acceptance condition).
// Only on request (--png): it overwrites the same file on every run.
static void save_zl_tree_png(const spot::twa_graph_ptr& aut) {
    spot::zielonka_tree zl_tree(aut->acc());
    const std::string dot_path = "img/zl_tree.dot";
    const std::string png_path = "img/zl_tree.png";
    {
        std::ofstream dot_out(dot_path);
        if (!dot_out) {
            std::cerr << "Error: cannot write to " << dot_path << "\n";
            return;
        }
        zl_tree.dot(dot_out);
    }
    const std::string cmd = "dot -Tpng " + dot_path + " -o " + png_path;
    int ret = std::system(cmd.c_str());
    if (ret != 0)
        std::cerr << "Warning: GraphViz 'dot' failed (code " << ret << ")\n";
    else
        std::cout << "PNG saved to " << png_path << "\n";
    std::remove(dot_path.c_str());
}

using Clock = std::chrono::steady_clock;
static double ms_since(Clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

// Timing/statistics lines have the form "time.<side>.<key>_ms: <value>" or
// "stat.<side>.<key>: <value>" so that scripts can grep them.  All times
// are wall clock in milliseconds, measured inside the process.
static void print_time(const char* key, double ms) {
    std::cout << "time." << key << "_ms: " << std::fixed << std::setprecision(3)
              << ms << std::defaultfloat << "\n";
}
template <class T>
static void print_stat(const char* key, const T& v) {
    std::cout << "stat." << key << ": " << v << "\n";
}

// ltlsynt's back-end (algorithms LAR and ACD), run on a given deterministic
// automaton with Spot's library, following spot::ltl_to_game (synthesis.cc):
//   paritize: LAR = to_parity + reduce_parity_here(dpa, false); ACD = acd_transform
//   split:    set_synthesis_outputs + split_2step (environment moves first,
//             i.e. Mealy semantics)
//   solve:    solve_game (true iff the system wins from the initial state)
struct ParityBackendRun {
    bool realizable = false;
    double paritize_ms = 0, split_ms = 0, solve_ms = 0;
    unsigned parity_states = 0, parity_colors = 0, game_states = 0, game_colors = 0;
};

static ParityBackendRun run_parity_backend(const spot::twa_graph_ptr& aut,
                                           const std::vector<std::string>& outputs,
                                           bool use_acd) {
    ParityBackendRun r;
    bdd outs = bddtrue;
    for (const spot::formula& ap : aut->ap())
        if (std::find(outputs.begin(), outputs.end(), ap.ap_name()) != outputs.end())
            outs &= bdd_ithvar(aut->register_ap(ap));

    auto t0 = Clock::now();
    spot::twa_graph_ptr dpa;
    if (use_acd) {
        dpa = spot::acd_transform(aut);
    } else {
        dpa = spot::to_parity(aut);
        spot::reduce_parity_here(dpa, false);
    }
    r.paritize_ms = ms_since(t0);
    r.parity_states = dpa->num_states();
    r.parity_colors = dpa->num_sets();
    std::cout << "Parity automaton: " << r.parity_states << " states, "
              << r.parity_colors << " colors\n";

    t0 = Clock::now();
    spot::synthesis_info gi;
    spot::set_synthesis_outputs(dpa, outs);
    spot::twa_graph_ptr arena = spot::split_2step(dpa, gi);
    spot::set_synthesis_outputs(arena, outs);
    r.split_ms = ms_since(t0);
    r.game_states = arena->num_states();
    r.game_colors = arena->num_sets();
    std::cout << "Game: " << r.game_states << " states, " << r.game_colors << " colors\n";

    t0 = Clock::now();
    r.realizable = spot::solve_game(arena);
    r.solve_ms = ms_since(t0);
    return r;
}

static void print_usage(const char* prog) {
    std::cerr <<
        "Usage: " << prog << " <file.tlsf> [options]\n"
        "  --no-ltlsynt              run MTDSWA only\n"
        "  --ltlsynt-only            run the ltlsynt reference only\n"
        "  --ltlsynt-timeout=SECS    time limit for ltlsynt (default 60)\n"
        "  --ltlsynt-opts='OPTS'     extra ltlsynt options, e.g. '--algo=acd'\n"
        "  --trans-opts='OPTS'       Spot translator options for the translation,\n"
        "                            e.g. 'simul=0,tls-impl=1,wdba-minimize=2'\n"
        "                            (the settings ltlsynt uses)\n"
        "  --backend=NAME            game solver on the translated automaton:\n"
        "                            mtdswa (default), or ltlsynt's back-ends via\n"
        "                            Spot's library: lar, acd (Mealy only; implies\n"
        "                            --no-ltlsynt)\n"
        "  --tree=NAME               tree the MTDSWA solver recurses over:\n"
        "                            feasible (default) or zielonka\n"
        "  --no-simplify             translate the formula as given; by default\n"
        "                            it is first simplified as ltlsynt does\n"
        "                            (--polarity, --global-equivalence; MTDSWA\n"
        "                            and the back-ends)\n"
        "  --no-decompose            translate the formula as one; by default it\n"
        "                            is split into parts with disjoint outputs,\n"
        "                            as ltlsynt does (--decompose), each part\n"
        "                            translated and solved on its own (MTDSWA and\n"
        "                            the back-ends)\n"
        "  --png                     write img/zl_tree.png (of the first part)\n"
        "\n"
        "Timing (wall clock, ms, in-process):\n"
        "  time.mtdswa.total_ms = simplify + decompose + translate + sbacc\n"
        "    + setup + build + graph + tree + solve, each summed over the parts.\n"
        "    Per-part sums are printed as running totals after each step (the\n"
        "    last value of a key is the final one); stat.aut.* has one line per\n"
        "    part.\n"
        "    It excludes syfco and formula parsing (reported separately), as\n"
        "    ltlsynt's own total excludes process start-up and parsing.\n"
        "  time.ltlsynt.total_ms is ltlsynt's self-reported total_time (--csv).\n"
        "\n"
        "Exit codes: both sides: 0 = MATCH, 1 = MISMATCH, 2 = inconclusive.\n"
        "            one side only: 0 = verdict produced, 2 = error/timeout.\n";
}

int main(int argc, char const *argv[])
{
    std::string path;
    bool png = false;
    bool run_mtdswa = true;
    bool run_ltlsynt = true;
    unsigned ltlsynt_timeout = 60;
    std::string ltlsynt_opts;
    std::string trans_opts;
    std::string backend = "mtdswa";
    std::string tree_name = "feasible";
    bool simplify = true;
    bool decompose = true;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--png") png = true;
        else if (a == "--no-ltlsynt") run_ltlsynt = false;
        else if (a == "--no-simplify") simplify = false;
        else if (a == "--no-decompose") decompose = false;
        else if (a == "--ltlsynt-only") run_mtdswa = false;
        else if (a.rfind("--ltlsynt-timeout=", 0) == 0)
            ltlsynt_timeout = std::stoul(a.substr(18));
        else if (a.rfind("--ltlsynt-opts=", 0) == 0)
            ltlsynt_opts = a.substr(15);
        else if (a.rfind("--trans-opts=", 0) == 0)
            trans_opts = a.substr(13);
        else if (a.rfind("--backend=", 0) == 0)
            backend = a.substr(10);
        else if (a.rfind("--tree=", 0) == 0)
            tree_name = a.substr(7);
        else if (a.rfind("--", 0) == 0 || !path.empty()) { path.clear(); break; }
        else path = a;
    }
    if (backend != "mtdswa" && backend != "lar" && backend != "acd")
        path.clear();
    if (tree_name != "feasible" && tree_name != "zielonka")
        path.clear();
    const SwaTree tree = tree_name == "zielonka" ? SwaTree::Zielonka : SwaTree::Feasible;
    if (backend != "mtdswa")
        run_ltlsynt = false;
    if (path.empty() || (!run_mtdswa && !run_ltlsynt)) {
        print_usage(argv[0]);
        return 2;
    }

    // Unbuffered, so a run killed by a time or memory limit still shows
    // how far it got (translation vs. solving) and the times so far.
    std::cout << std::unitbuf;

    try {
        auto t0 = Clock::now();
        TlsfInfo info = extract_tlsf_info(path);
        const double syfco_ms = ms_since(t0);

        std::cout << "File: " << path << "\n";
        std::cout << "INPUTS: ";
        for (const auto& s : info.inputs) std::cout << s << ' ';
        std::cout << "\nOUTPUTS: ";
        for (const auto& s : info.outputs) std::cout << s << ' ';
        std::cout << "\nLTL: " << info.ltl << '\n';
        std::cout << "Semantics: " << info.semantics
                  << " (" << (info.mealy_semantics ? "Mealy" : "Moore") << ")\n";

        bool swa_realizable = false;
        if (run_mtdswa) {
            print_time("mtdswa.syfco", syfco_ms);

            t0 = Clock::now();
            spot::formula f = spot::parse_formula(info.ltl);
            // Creating the BDD dictionary initializes BuDDy (bdd_init, about
            // 2.5 ms) if nothing has yet.  ltlsynt does so before its timer
            // starts (its synthesis_info is made in main), so this is done
            // here, outside the totals, and not in the first timed step (the
            // simplification).
            spot::bdd_dict_preorder dict;
            double parse_ms = ms_since(t0);

            // ltlsynt's preprocessing (tests-common/prepare_spec.hh): the
            // simplification and the decomposition into parts with disjoint
            // outputs, each translated and solved on its own.
            PreparedSpec spec = prepare_spec(f, info.inputs, info.outputs,
                                             info.mealy_semantics, simplify, decompose);
            if (simplify)
                std::cout << "Simplified: " << spec.removed << " propositions removed"
                          << (spec.removed ? " (" + spec.mapping + ")" : "") << "\n";
            const size_t nparts = spec.parts.size();
            if (decompose)
                std::cout << "Decomposed: " << nparts << (nparts == 1 ? " part" : " parts") << "\n";

            // Turn order is encoded only through the BDD variable order:
            // the player whose variables are registered first moves first.
            //   Mealy: inputs first (environment moves, then system answers)
            //   Moore: outputs first (system commits, then environment moves)
            // The parts share one dictionary, so this holds for all of them.
            t0 = Clock::now();
            std::unordered_set<spot::formula> come_first;
            for (const std::string& s : info.mealy_semantics ? info.inputs : info.outputs)
                come_first.insert(spot::formula::ap(s));
            for (SpecPart& part : spec.parts)   // traverse is not const
                part.f.traverse([&](const spot::formula& g) {
                    if (g.is(spot::op::ap) && come_first.count(g))
                        dict.register_proposition(g);
                    return false;
                });
            parse_ms += ms_since(t0);
            print_time("mtdswa.parse", parse_ms);
            print_time("mtdswa.simplify", spec.simplify_ms);
            print_time("mtdswa.decompose", spec.decompose_ms);
            print_stat("mtdswa.simplify_removed", spec.removed);
            print_stat("mtdswa.parts", nparts);
            const double prep_ms = spec.simplify_ms + spec.decompose_ms;

            // Translator options (spot::option_map syntax).  By default
            // Spot's defaults; ltlsynt itself uses simul=0,tls-impl=1.
            spot::option_map trans_om;
            if (const char* bad = trans_om.parse_options(trans_opts.c_str()))
                throw std::runtime_error(std::string("bad --trans-opts near: ") + bad);
            if (!trans_opts.empty())
                std::cout << "Translator options: " << trans_opts << "\n";
            spot::translator trans(dict, &trans_om);
            trans.set_type(spot::postprocessor::Generic);
            trans.set_pref(spot::postprocessor::Deterministic | spot::postprocessor::Complete);

            const bool use_backend = backend != "mtdswa";
            if (use_backend && !info.mealy_semantics) {
                std::cout << "Backend " << backend << ": not applicable "
                             "(Spot's games let the environment move first, i.e. "
                             "Mealy; this spec is Moore)\n";
                return 2;
            }
            const std::string bkey = backend == "acd" ? "acd" : "lar";

            // The parts one after the other, stopping at the first
            // unrealizable one.  Times and sizes are printed as running
            // totals after each step (scripts take the last value), so a
            // run stopped by a limit still shows how far it got.
            double translate_ms = 0;
            unsigned aut_states = 0, max_part_states = 0;
            SwaSolveStats st;          // MTDSWA, summed over the parts
            ParityBackendRun bsum;     // back-end, summed over the parts
            bool realizable = true;
            for (size_t k = 0; k < nparts; ++k) {
                const SpecPart& part = spec.parts[k];
                if (nparts > 1) {
                    std::cout << "Part " << k + 1 << "/" << nparts << ", outputs:";
                    for (const std::string& o : part.outputs)
                        std::cout << ' ' << o;
                    std::cout << "\nPart formula: " << part.f << "\n";
                }
                std::cout << "Translating...\n";
                t0 = Clock::now();
                spot::twa_graph_ptr aut = trans.run(part.f);
                translate_ms += ms_since(t0);
                print_time("mtdswa.translate", translate_ms);

                aut_states += aut->num_states();
                max_part_states = std::max(max_part_states, aut->num_states());
                std::cout << "Deterministic: " << aut->prop_universal() << "\n";
                std::cout << "States: " << aut->num_states() << "\n";
                std::cout << "Acceptance: " << aut->get_acceptance() << "\n";
                // Separate processes (one per back-end) translate the same
                // formulas with the same settings; these (one line per part)
                // let scripts check they got the same automata.
                print_stat("aut.states", aut->num_states());
                print_stat("aut.edges", aut->num_edges());
                print_stat("aut.colors", aut->num_sets());
                print_stat("mtdswa.aut_states", aut_states);
                print_stat("mtdswa.max_part_states", max_part_states);

                if (png && k == 0)   // the first part only: one file name
                    save_zl_tree_png(aut);

                bool part_realizable;
                if (use_backend) {
                    std::cout << "Solving with " << (backend == "acd" ? "ACD" : "LAR") << "...\n";
                    ParityBackendRun r = run_parity_backend(aut, part.outputs, backend == "acd");
                    part_realizable = r.realizable;
                    bsum.paritize_ms += r.paritize_ms;
                    bsum.split_ms += r.split_ms;
                    bsum.solve_ms += r.solve_ms;
                    bsum.parity_states += r.parity_states;
                    bsum.parity_colors = std::max(bsum.parity_colors, r.parity_colors);
                    bsum.game_states += r.game_states;
                    bsum.game_colors = std::max(bsum.game_colors, r.game_colors);
                    print_time((bkey + ".paritize").c_str(), bsum.paritize_ms);
                    print_time((bkey + ".split").c_str(), bsum.split_ms);
                    print_time((bkey + ".solve").c_str(), bsum.solve_ms);
                    const double solver = bsum.paritize_ms + bsum.split_ms + bsum.solve_ms;
                    print_time((bkey + ".solver").c_str(), solver);
                    print_time((bkey + ".total").c_str(), prep_ms + translate_ms + solver);
                    print_stat((bkey + ".parity_states").c_str(), bsum.parity_states);
                    print_stat((bkey + ".parity_colors").c_str(), bsum.parity_colors);
                    print_stat((bkey + ".game_states").c_str(), bsum.game_states);
                    print_stat((bkey + ".game_colors").c_str(), bsum.game_colors);
                } else {
                    // MTDTWA (SolveAutEL) is not used here: it has a known bug.
                    // dtwa_to_mtdswa maps the initial state to root 0, so the
                    // part is realizable iff state 0 is winning.
                    std::cout << "Solving with MTDSWA...\n";
                    SwaSolveStats pst;
                    StateSet win = SolveAutEL_swa(aut, part.outputs, &pst, tree);
                    part_realizable = win.count(0) > 0;
                    add_swa_stats(st, pst);
                    print_time("mtdswa.sbacc", st.sbacc_ms);
                    print_time("mtdswa.setup", st.setup_ms);
                    print_time("mtdswa.build", st.build_ms);
                    print_time("mtdswa.graph", st.graph_ms);
                    print_time("mtdswa.tree", st.tree_ms);
                    print_time("mtdswa.solve", st.solve_ms);
                    print_time("mtdswa.attractor", st.attractor_ms);
                    print_time("mtdswa.search", st.search_ms);
                    print_time("mtdswa.solver", st.total_ms);
                    print_time("mtdswa.total", prep_ms + translate_ms + st.total_ms);
                    print_stat("mtdswa.sbacc_states", st.sbacc_states);
                    print_stat("mtdswa.mtdswa_roots", st.mtdswa_roots);
                    print_stat("mtdswa.graph_nodes", st.graph_nodes);
                    print_stat("mtdswa.acc_sets", st.acc_sets);
                    print_stat("mtdswa.tree", swa_tree_name(st.tree));
                    print_stat("mtdswa.tree_nodes", st.tree_nodes);
                    print_stat("mtdswa.searches", st.searches);
                    print_stat("mtdswa.recursive_calls", st.recursive_calls);
                    print_stat("mtdswa.attractor_calls", st.attractor_calls);
                    print_stat("mtdswa.attractor_evals", st.attractor_evals);
                    print_stat("mtdswa.attractor_steps", st.attractor_steps);
                }
                if (!part_realizable) {
                    realizable = false;
                    if (nparts > 1)
                        std::cout << "Part " << k + 1 << " is unrealizable\n";
                    break;
                }
            }

            if (use_backend) {
                std::cout << "Realizable (" << bkey << "): " << (realizable ? "Yes" : "No") << "\n";
                return 0;
            }
            swa_realizable = realizable;
            std::cout << "Realizable (mtdswa): " << (swa_realizable ? "Yes" : "No") << "\n";

            if (!run_ltlsynt)
                return 0;
        }

        LtlsyntTlsfResult ref = ltlsynt_tlsf_realizability(path, info, ltlsynt_timeout,
                                                           ltlsynt_opts);
        std::cout << "Mealy-converted LTL (syfco -os): " << ref.mealy_formula << "\n";
        std::cout << "Realizable (ltlsynt): " << to_string(ref.verdict) << "\n";
        print_time("ltlsynt.process", ref.process_ms);
        if (ref.stats.ok) {
            const LtlsyntCsv& c = ref.stats;
            print_time("ltlsynt.total", c.ms("total_time"));
            print_time("ltlsynt.trans", c.ms("sum_trans_time"));
            print_time("ltlsynt.split", c.ms("sum_split_time"));
            print_time("ltlsynt.todpa", c.ms("sum_todpa_time"));
            print_time("ltlsynt.solve", c.ms("sum_solve_time"));
            print_stat("ltlsynt.algo", c.get("algo", "-"));
            print_stat("ltlsynt.subspecs", c.get("subspecs", "-"));
            print_stat("ltlsynt.max_trans_states", c.get("max_trans_states", "-"));
            print_stat("ltlsynt.max_game_states", c.get("max_game_states", "-"));
        }
        if (ref.verdict == LtlsyntVerdict::Timeout || ref.verdict == LtlsyntVerdict::Error) {
            if (ref.verdict == LtlsyntVerdict::Error)
                std::cerr << "ltlsynt output:\n" << ref.raw_output;
            if (run_mtdswa)
                std::cout << "RESULT: INCONCLUSIVE\n";
            return 2;
        }
        if (!run_mtdswa)
            return 0;

        const bool ref_realizable = ref.verdict == LtlsyntVerdict::Realizable;
        if (ref_realizable != swa_realizable) {
            std::cout << "RESULT: MISMATCH\n";
            return 1;
        }
        std::cout << "RESULT: MATCH\n";
        return 0;
    } catch (const std::exception& e) {
        std::cout << "ERROR: " << e.what() << "\n";
        if (run_mtdswa && run_ltlsynt)
            std::cout << "RESULT: INCONCLUSIVE\n";
        return 2;
    }
}
