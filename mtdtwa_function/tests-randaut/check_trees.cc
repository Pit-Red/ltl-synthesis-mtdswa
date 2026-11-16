// Cross-check of the two trees the MTDSWA solver can recurse over: the
// feasible tree (SwaTree::Feasible, the default, feasible_tree.hh) and
// Spot's Zielonka tree (SwaTree::Zielonka).  Both must give the same
// winning region on every automaton.
//
// The automata are random, complete and deterministic, built as randaut -D
// builds them (spot::random_graph; acceptance from spot::acc_cond::acc_code,
// the specifications randaut -A takes), with inputs i1, i2 and outputs o1,
// o2.  The inputs are registered first, so the environment moves first
// (Mealy).  Each acceptance family is tried with state-based and with
// transition-based acceptance (the solver converts the latter with sbacc).
//
// Usage: tree_check [N [SEED]]
//   N     automata per configuration (default 300; 14 configurations)
//   SEED  seed of the first configuration (default 1; configuration k uses
//         SEED + k, so a configuration's automata do not depend on N)
// Exit code: 0 if the winning regions agree on every automaton, 1 if not;
// the first automata that disagree are printed in HOA format.
#include "solve_el_aut_swa.hh"
#include <spot/misc/random.hh>
#include <spot/tl/apcollect.hh>
#include <spot/twaalgos/hoa.hh>
#include <spot/twaalgos/randomgraph.hh>
#include <algorithm>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

int main(int argc, char** argv)
{
    auto usage = [&] {
        std::cerr << "Usage: " << argv[0] << " [N [SEED]]\n";
        return 2;
    };
    if (argc > 3)
        return usage();
    unsigned n = 300, seed0 = 1;
    try {
        if (argc > 1) n = std::stoul(argv[1]);
        if (argc > 2) seed0 = std::stoul(argv[2]);
    } catch (const std::exception&) {
        return usage();
    }

    const char* families[] = {
        "parity max even 3..8",
        "parity min odd 3..8",
        "Rabin 1..4",
        "Streett 1..4",
        "generalized-Rabin 2 1..2 1..2",
        "generalized-Buchi 2..4",
        "random 2..7",
    };
    const unsigned max_shown = 3;

    spot::bdd_dict_ptr dict = spot::make_bdd_dict();
    spot::atomic_prop_set aps;   // in creation order: i1 i2 o1 o2
    for (const char* p : {"i1", "i2", "o1", "o2"})
        aps.insert(spot::formula::ap(p));
    const std::vector<std::string> outputs = {"o1", "o2"};

    unsigned total = 0, bad = 0, k = 0;
    for (const char* family : families)
        for (bool state_acc : {true, false}) {
            spot::srand(seed0 + k++);
            unsigned config_bad = 0;
            for (unsigned i = 0; i < n; ++i) {
                spot::acc_cond::acc_code code(family);
                const unsigned accs = code.used_sets().max_set();
                const int states = spot::rrand(2, 12);
                spot::twa_graph_ptr aut = spot::random_graph(
                    states, 0.3, &aps, dict, accs, 0.2, 0.5,
                    /*deterministic*/ true, state_acc);
                aut->set_acceptance(accs, code);
                std::ostringstream hoa;
                spot::print_hoa(hoa, aut);

                StateSet wz = SolveAutEL_swa(aut, outputs, nullptr, SwaTree::Zielonka);
                StateSet wf = SolveAutEL_swa(aut, outputs, nullptr, SwaTree::Feasible);
                ++total;
                if (wz == wf)
                    continue;
                ++config_bad;
                if (++bad <= max_shown) {
                    auto show = [](const StateSet& w) {
                        std::vector<unsigned> v(w.begin(), w.end());
                        std::sort(v.begin(), v.end());
                        std::ostringstream o;
                        o << "{";
                        for (unsigned s : v)
                            o << ' ' << s;
                        o << " }";
                        return o.str();
                    };
                    std::cout << "DISAGREEMENT (" << family
                              << (state_acc ? ", state-based" : ", transition-based")
                              << ", seed " << seed0 + k - 1 << ", automaton " << i
                              << "): player 0 wins from " << show(wz)
                              << " (Zielonka tree), " << show(wf)
                              << " (feasible tree)\n"
                              << hoa.str() << "\n";
                }
            }
            std::cout << family << (state_acc ? ", state-based: " : ", transition-based: ")
                      << n << " automata, " << config_bad << " disagreements\n";
        }
    std::cout << "TOTAL: " << total << " automata, " << bad << " disagreements\n"
              << (bad ? "FAIL" : "PASS") << "\n";
    return bad ? 1 : 0;
}
