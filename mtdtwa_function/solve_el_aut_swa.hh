#ifndef SOLVE_EL_AUT_SWA_HH
#define SOLVE_EL_AUT_SWA_HH

#include <spot/twa/twagraph.hh>
#include <string>
#include <vector>
#include <unordered_set>

// --- Public alias for the winning set ---
using StateSet = std::unordered_set<spot::twa_graph::state_num>;

/**
 * Where SolveAutEL_swa spends its time (wall clock, milliseconds) and how
 * big the intermediate structures are.  Filled only if a pointer is passed.
 * The phases add up to total_ms (up to timer overhead):
 *   sbacc     spot::sbacc (move acceptance marks from edges to states)
 *   setup     variable lists and BDDs of the two players
 *   build     dtwa_to_mtdswa + sinks_as_states + accepting-sink detection
 *   zielonka  Zielonka tree of the acceptance condition
 *   solve     recursive Emerson-Lei game solving; attractor_ms is the part
 *             of it spent inside attractor computations
 */
struct SwaSolveStats {
    double sbacc_ms = 0, setup_ms = 0, build_ms = 0, zielonka_ms = 0;
    double solve_ms = 0, attractor_ms = 0, total_ms = 0;

    unsigned input_states = 0;    // states of the automaton passed in
    unsigned sbacc_states = 0;    // states after sbacc
    unsigned mtdswa_roots = 0;    // MTDSWA states, including sink states
    unsigned acc_sets = 0;        // acceptance sets (colors)
    unsigned zielonka_nodes = 0;
    unsigned long recursive_calls = 0;   // calls of the recursive solver
    unsigned long attractor_calls = 0;
    unsigned long attractor_rounds = 0;  // fixpoint iterations, summed
    unsigned long quantify_calls = 0;    // bdd_mt_quantify_to_bool calls
};

/**
 * SolveAutEL_swa:
 *   Solve the Emerson–Lei game for a deterministic TWA,
 *   using mtdswa (state-based acceptance) instead of mtdtwa.
 *
 *   This avoids the bug where dtwa_to_mtdtwa collapses accepting
 *   sink states into bddtrue, bypassing the terminal callback.
 *   With mtdswa + sinks_as_states(), sinks become proper states
 *   with acceptance colors that the HierachicalChecker can evaluate.
 *
 * @param aut
 *      A deterministic TWA (spot::twa_graph_ptr).
 *      Will be converted to state-based acceptance internally if needed.
 *
 * @param controllable_vars_names
 *      Names of atomic propositions controlled by player 0.
 *
 * @param stats
 *      Optional; if non-null, receives sub-timings and sizes.
 *
 * @return
 *      The set of states from which player 0 wins.
 */
StateSet SolveAutEL_swa(
    spot::twa_graph_ptr aut,
    std::vector<std::string> controllable_vars_names,
    SwaSolveStats* stats = nullptr
);

#endif // SOLVE_EL_AUT_SWA_HH
