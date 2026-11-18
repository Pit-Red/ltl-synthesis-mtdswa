// The MTBDDs of an MTDSWA as one explicit graph, built once per solve
// (SolveAutEL_swa).  The attractor computations run on it
// (solve_el_aut_swa.cc); with the feasible tree it also gives the successor
// lists of the states for the cycle search (feasible_tree.hh), so the
// MTBDDs are traversed only once, and from them the predecessor lists of
// the states for the attractors' start from a closed part.
//
// A state's transitions are one MTBDD over the atomic propositions; its
// leaves are the successor states.  Node ids: 0..n-1 are the states (each
// state is also the MTBDD leaf that leads to it), n..n+m-1 the internal
// MTBDD nodes reachable from the states' roots, numbered children first.
// The structure does not depend on the player; only which player chooses
// a node's variable does (owner).
//
// Relation to Spot's graph classes (Spot 2.15.1), to discuss with the Spot
// developers if this is proposed upstream:
//   - spot::backprop_graph (spot/twaalgos/backprop.hh) is an AND/OR game
//     graph with counters and backward propagation.  Spot encodes MTBDD
//     nodes into it on the fly (backprop_bdd_encoder in
//     spot/twaalgos/mtdswa.cc, internal; mtdfa_to_backprop in
//     spot/twaalgos/ltlf2dfa.hh, public, for MTDFAs) and solves one
//     reachability game, stopping once the initial state is decided.  It
//     does not fit the Emerson-Lei solver: a decided vertex can never
//     change and there is no reset, so it solves one game, while the solver
//     computes tens of thousands of attractors (different seeds, excluded
//     states and players) on the same MTBDDs; it would have to be rebuilt
//     for every call.  It also only propagates backward from decided
//     vertices, while the attractor here first evaluates top-down with
//     short-circuit (solve_el_aut_swa.cc).  What would make it usable:
//     values stamped per call instead of the permanent determined/counter
//     fields, the owner of a vertex given per player, and an exported
//     encoder from MTDSWAs.
//   - spot::adjlist (spot/graph/adjlist.hh), on which backprop_graph is
//     built, could hold the parent lists (node data lo/hi/owner, one
//     new_edge(child, parent) per edge).  It is meant for graphs that grow:
//     its edges are linked lists (8 bytes per edge, a node's edges
//     scattered in memory).  This graph does not change once built, so the
//     parents are stored contiguously per node (CSR, 4 bytes per edge).
//   - spot::digraph (spot/graph/graph.hh), behind twa_graph, stores more
//     per edge (source, destination, next link, data); same objection.
//   - Spot's encoders map BDD nodes to vertices with hash maps
//     (robin_hood).  Here a table indexed by BuDDy's node numbers does it:
//     the MTBDD nodes exist before the graph is built, so their numbers are
//     below the table size.  Replacing a std::unordered_map by this table
//     cut the construction of an earlier version of this graph from 320 to
//     127 ms, summed over 61 SYNTCOMP files (robin_hood was not measured).
//     The table is calloc'd, so its size (BuDDy's whole node table) costs
//     nothing for small MTBDDs.
// None of these classes traverses MTBDDs into a graph, which is most of
// this file.
#pragma once
#include <bddx.h>
#include <spot/twaalgos/mtdswa.hh>
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <memory>
#include <new>
#include <numeric>
#include <vector>

namespace mtbdd_graph {

// The MTBDD constants, as children or roots.
constexpr int kFalse = -1, kTrue = -2;

struct Graph {
    unsigned n = 0;                  // states
    unsigned m = 0;                  // internal nodes
    std::vector<int> root;           // per state: node id, kFalse or kTrue
    std::vector<int> lo, hi;         // per internal node: node n + i at index i
    std::vector<uint8_t> owner;      // per internal node: the player who
                                     // chooses its variable (0 or 1)
    // Parents of every node id (CSR): the internal nodes that have it as a
    // child, and the states whose root it is.  A parent below n is such a
    // root link.
    std::vector<unsigned> par_begin, par;
    // Predecessors of every state (CSR), filled by build_predecessors(): the
    // states whose MTBDD has state t as a leaf are
    //   pred[pred_begin[t]], ..., pred[pred_begin[t+1] - 1].
    std::vector<unsigned> pred_begin, pred;

    // vars0 / vars1: the variables (cubes) players 0 / 1 choose.
    Graph(const spot::mtdswa_ptr& mt, const bdd& vars0, const bdd& vars1)
        : n(mt->num_roots()), root(n)
    {
        // Per BDD variable: the player who chooses it; 2 if neither does,
        // which node_of rejects.
        std::vector<uint8_t> var_owner(bdd_varnum(), 2);
        for (int b = vars0.id(); b > 1; b = bdd_high(b))
            var_owner[bdd_var(b)] = 0;
        for (int b = vars1.id(); b > 1; b = bdd_high(b))
            var_owner[bdd_var(b)] = 1;

        // BDD node -> internal node id + 1 (0: not seen yet), indexed by
        // BuDDy's node number: the MTBDD nodes all exist already, so they
        // are below the table size.  The table spans BuDDy's whole node
        // table (524288 entries as Spot initializes BuDDy, more only if
        // BuDDy had to grow it), so it is calloc'd: calloc normally gets
        // zero pages from the system, and only the pages holding MTBDD
        // nodes are ever written.  Filling a vector with -1 instead cost
        // ~0.7 ms per solve, more than the rest of a small solve.
        const size_t nalloc = bdd_getallocnum();
        std::unique_ptr<int[], decltype(&std::free)> idx(
            static_cast<int*>(std::calloc(nalloc, sizeof(int))), &std::free);
        if (!idx)
            throw std::bad_alloc();
        for (unsigned s = 0; s < n; ++s)
            root[s] = node_of(mt->states[s].id(), idx.get(), nalloc, var_owner);
        m = lo.size();

        // Parent lists (CSR): the parents of node x are
        //   par[par_begin[x]], ..., par[par_begin[x+1] - 1].
        // The edges child -> parent: the two children of every internal
        // node, and every state's root (a root link, parent s < n).
        // Constants have no list.
        const unsigned N = n + m;
        // 1. par_begin[x + 1] = the number of parents of x.
        par_begin.assign(N + 1, 0);
        for (unsigned i = 0; i < m; ++i) {
            if (lo[i] >= 0) ++par_begin[lo[i] + 1];
            if (hi[i] >= 0) ++par_begin[hi[i] + 1];
        }
        for (unsigned s = 0; s < n; ++s)
            if (root[s] >= 0) ++par_begin[root[s] + 1];
        // 2. Prefix sums: par_begin[x] = where x's list starts in par.
        std::partial_sum(par_begin.begin(), par_begin.end(), par_begin.begin());
        // 3. Each parent goes to the next free place in its child's list.
        par.resize(par_begin[N]);
        // pos[x]: the next free place in x's list; it starts at
        // par_begin[x] and, once all parents are stored, reaches
        // par_begin[x + 1].
        std::vector<unsigned> pos(par_begin.begin(), par_begin.end() - 1);
        for (unsigned i = 0; i < m; ++i) {
            if (lo[i] >= 0) par[pos[lo[i]]++] = n + i;
            if (hi[i] >= 0) par[pos[hi[i]]++] = n + i;
        }
        for (unsigned s = 0; s < n; ++s)
            if (root[s] >= 0) par[pos[root[s]]++] = s;
    }

    // Sorted successor states of every state: the leaves below its root.
    std::vector<std::vector<unsigned>> successors() const
    {
        // leaves[x]: the sorted states below node x.  Node s < n is the leaf
        // that leads to state s, so leaves[s] = {s}: the lists stop at
        // leaves and do not go on into s's own MTBDD.  Children have smaller
        // ids, so their lists are ready.  A constant has no states below it.
        static const std::vector<unsigned> none;
        std::vector<std::vector<unsigned>> leaves(n + m);
        for (unsigned s = 0; s < n; ++s)
            leaves[s] = {s};
        for (unsigned i = 0; i < m; ++i) {
            const auto& a = lo[i] >= 0 ? leaves[lo[i]] : none;
            const auto& b = hi[i] >= 0 ? leaves[hi[i]] : none;
            auto& node_leaves = leaves[n + i];
            node_leaves.reserve(a.size() + b.size());
            std::set_union(a.begin(), a.end(), b.begin(), b.end(),
                           std::back_inserter(node_leaves));
        }
        std::vector<std::vector<unsigned>> succ_lists(n);
        for (unsigned s = 0; s < n; ++s)
            if (root[s] >= 0)
                succ_lists[s] = leaves[root[s]];
        return succ_lists;
    }

    // Fills the predecessor lists from succ_lists, the successor lists of
    // the states (successors()), with the same three steps as the parent
    // lists.  The predecessors of state t are
    //   pred[pred_begin[t]], ..., pred[pred_begin[t+1] - 1],
    // in increasing order.
    void build_predecessors(const std::vector<std::vector<unsigned>>& succ_lists)
    {
        assert(succ_lists.size() == n);
        // 1. pred_begin[t + 1] = the number of predecessors of state t.
        pred_begin.assign(n + 1, 0);
        for (unsigned s = 0; s < n; ++s)
            for (unsigned succ_state : succ_lists[s])
                ++pred_begin[succ_state + 1];
        // 2. Prefix sums: pred_begin[t] = where t's list starts in pred.
        std::partial_sum(pred_begin.begin(), pred_begin.end(), pred_begin.begin());
        // 3. Each state goes to the next free place in the lists of its
        //    successors (pos[t], as for the parent lists).
        pred.resize(pred_begin[n]);
        std::vector<unsigned> pos(pred_begin.begin(), pred_begin.end() - 1);
        for (unsigned s = 0; s < n; ++s)
            for (unsigned succ_state : succ_lists[s])
                pred[pos[succ_state]++] = s;
    }

private:
    // The id of BuDDy node r; r and the nodes below it are numbered first
    // if they are new, children before parents.  idx: BuDDy node -> id + 1
    // (0: not seen yet).  The depth of the recursion is bounded by the
    // number of BDD variables.
    int node_of(int r, int* idx, [[maybe_unused]] size_t nalloc,
                const std::vector<uint8_t>& var_owner)
    {
        if (r == 0)
            return kFalse;
        if (r == 1)
            return kTrue;
        if (bdd_is_terminal(r)) {
            int t = bdd_get_terminal(r);
            assert(t >= 0 && (unsigned) t < n);
            return t;
        }
        assert((size_t) r < nalloc);
        if (idx[r])
            return idx[r] - 1;
        int l = node_of(bdd_low(r), idx, nalloc, var_owner);
        int h = node_of(bdd_high(r), idx, nalloc, var_owner);
        int u = n + lo.size();
        lo.push_back(l);
        hi.push_back(h);
        assert(var_owner[bdd_var(r)] < 2);   // every variable has an owner
        owner.push_back(var_owner[bdd_var(r)]);
        idx[r] = u + 1;
        return u;
    }
};

} // namespace mtbdd_graph
