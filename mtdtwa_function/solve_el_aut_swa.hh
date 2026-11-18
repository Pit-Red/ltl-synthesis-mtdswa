#ifndef SOLVE_EL_AUT_SWA_HH
#define SOLVE_EL_AUT_SWA_HH

#include <spot/twa/twagraph.hh>
#include <string>
#include <vector>
#include <unordered_set>

// --- Public alias for the winning set ---
using StateSet = std::unordered_set<spot::twa_graph::state_num>;

/**
 * The tree of color sets the solver recurses over.
 *   Feasible  children computed during solving: the maximal color sets of
 *             opposite polarity realized by a cycle in the current trap
 *             (feasible_tree.hh); default
 *   Zielonka  Spot's Zielonka tree of the acceptance condition, built
 *             before solving
 */
enum class SwaTree { Feasible, Zielonka };

/**
 * Where SolveAutEL_swa spends its time (wall clock, milliseconds) and how
 * big the intermediate structures are.  Filled only if a pointer is passed.
 * The phases add up to total_ms (up to timer overhead):
 *   sbacc     spot::sbacc (move acceptance marks from edges to states)
 *   setup     variable lists and BDDs of the two players
 *   build     dtwa_to_mtdswa + sinks_as_states + accepting-sink detection
 *   graph     the MTBDDs of the MTDSWA as one graph, with parent links
 *             (mtbdd_graph.hh): the attractors run on it
 *   tree      before solving: Feasible: the successor lists of the states,
 *             from the graph (for the cycle search), and the predecessor
 *             lists (for the attractors); Zielonka: Spot's Zielonka tree
 *   solve     recursive Emerson-Lei game solving.  Parts of it:
 *             attractor_ms, time inside attractor computations;
 *             search_ms, time computing children (Feasible only)
 */
struct SwaSolveStats {
    double sbacc_ms = 0, setup_ms = 0, build_ms = 0, graph_ms = 0, tree_ms = 0;
    double solve_ms = 0, attractor_ms = 0, search_ms = 0, total_ms = 0;

    SwaTree tree = SwaTree::Feasible;   // the tree used
    unsigned input_states = 0;    // states of the automaton passed in
    unsigned sbacc_states = 0;    // states after sbacc
    unsigned mtdswa_roots = 0;    // MTDSWA states, including sink states
    unsigned graph_nodes = 0;     // internal MTBDD nodes in the graph
    unsigned acc_sets = 0;        // acceptance sets (colors)
    unsigned tree_nodes = 0;      // Zielonka: nodes of Spot's Zielonka
                                  // tree (all built); Feasible: color sets
                                  // whose maximal subsets of opposite
                                  // polarity the children search computed
    unsigned long searches = 0;   // children computations (Feasible)
    unsigned long recursive_calls = 0;   // calls of the recursive solver
    unsigned long attractor_calls = 0;
    unsigned long attractor_evals = 0;   // states evaluated from their
                                         // root (at most once per state
                                         // and call)
    unsigned long attractor_steps = 0;   // internal nodes evaluated, plus
                                         // losing parents re-checked when
                                         // a child won
};

/**
 * SolveAutEL_swa:
 *   Solve the Emerson–Lei game for a deterministic TWA,
 *   using mtdswa (state-based acceptance) instead of mtdtwa.
 *
 *   This avoids the bug where dtwa_to_mtdtwa collapses accepting
 *   sink states into bddtrue, bypassing the terminal callback.
 *   With mtdswa + sinks_as_states(), sinks become proper states
 *   with acceptance colors that the HierarchicalChecker can evaluate.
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
 * @param tree
 *      The tree the recursion follows (see SwaTree); both give the same
 *      winning set.
 *
 * @return
 *      The set of states from which player 0 wins.
 */
StateSet SolveAutEL_swa(
    spot::twa_graph_ptr aut,
    std::vector<std::string> controllable_vars_names,
    SwaSolveStats* stats = nullptr,
    SwaTree tree = SwaTree::Feasible
);

// "feasible" / "zielonka"
const char* swa_tree_name(SwaTree tree);

#endif // SOLVE_EL_AUT_SWA_HH
