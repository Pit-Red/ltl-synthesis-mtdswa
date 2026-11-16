// Feasible tree for the MTDSWA solver (solve_el_aut_swa.cc).
//
// The solver recurses over a tree of color sets of alternating polarity
// (polarity: whether the acceptance condition accepts the set).  In the
// Zielonka tree of the acceptance condition, the children of a color set C
// are the maximal subsets of C of opposite polarity, whether or not a cycle
// of the game visits exactly those colors.  The feasible tree only uses
// color sets that cycles realize: the children of C in a trap R are the
// maximal color sets D of opposite polarity that are the colors of a cyclic
// SCC of the states of R whose colors lie within C.  They are computed
// during solving, from the current trap (see SolveAutEL_swa_ft).
//
// The search for the children goes through SCCs, starting with the cyclic
// SCCs of the trap states whose colors lie within C.  An SCC S with colors
// D has a cycle through all its states, which realizes D, and every cycle in
// S has its colors within D.  So:
//   - if D has the polarity opposite to C's, D is a candidate;
//   - otherwise S can still contain cycles of the opposite polarity through
//     part of S.  Their color sets are subsets of D of the opposite
//     polarity, so each lies within one of the maximal subsets of D of the
//     opposite polarity (OppositeSubsets).  For each of these, the search
//     keeps the states of S whose colors lie within it and takes the cyclic
//     SCCs among them (sub-SCCs of S), which it treats in the same way.
// Example: Inf(0), C = {0,1}, states a (color 0) and b (color 1), edges
// a->b, b->a and b->b.  {a,b} is one SCC with D = {0,1}, accepting as C is,
// but the cycle b->b has colors {1}, rejecting.  {1} is the maximal
// rejecting subset of {0,1}; keeping the states whose colors lie within it
// leaves the SCC {b}: the child is {1}.
// The children are the maximal candidates.  max_opposite_cycles states the
// invariant and why the search ends.
//
// The successor graph comes from the MTDSWA's MTBDDs: the successors of a
// state are the terminals reachable from its root.
#pragma once
#include <bddx.h>
#include <spot/twaalgos/mtdswa.hh>
#include <algorithm>
#include <iterator>
#include <set>
#include <unordered_map>
#include <utility>
#include <vector>

namespace feasible {

using mark = spot::acc_cond::mark_t;

// The maximal subsets of a color set D of the opposite polarity (the sets
// the acceptance condition rejects if it accepts D, and accepts if it
// rejects D), as the Zielonka tree's children of D would be, largest first;
// the empty set can be one.  Computed when first asked for and kept, by
// color set.
class OppositeSubsets {
public:
    explicit OppositeSubsets(const spot::acc_cond& acc)
        : cond_(acc), negcond_(acc.num_sets(), acc.get_acceptance().complement()) {}

    const std::vector<mark>& of(mark D) {
        auto it = cache_.find(D);
        if (it != cache_.end())
            return it->second;
        spot::acc_cond c = (cond_.accepting(D) ? negcond_ : cond_).restrict_to(D);
        std::vector<size_model> models;
        max_models(c, D, models);
        std::vector<mark> subsets;
        subsets.reserve(models.size());
        for (auto& m : models)
            subsets.push_back(m.model);
        // node-based map: references stay valid after later insertions
        return cache_.emplace(D, std::move(subsets)).first->second;
    }

    // Color sets whose subsets have been computed.
    size_t computed() const { return cache_.size(); }

private:
    struct size_model { unsigned size; mark model; };
    spot::acc_cond cond_, negcond_;
    std::unordered_map<mark, std::vector<mark>> cache_;

    // Copied from Spot 2.15.1 (spot/twaalgos/zlktree.cc, max_models, with
    // stop_if_empty = false), where it is internal.  Spot is Copyright (C)
    // by the Spot authors and distributed under the GNU GPL, version 3 or
    // later.  Appends to `out` the maximal subsets of `colors` that satisfy
    // `cond`, largest first.
    static void max_models(spot::acc_cond cond, mark colors, std::vector<size_model>& out) {
        if (cond.accepting(colors)) {
            unsigned sz = colors.count();
            auto iter = out.begin();
            while (iter != out.end()) {
                if (iter->size < sz)
                    break;
                if (colors.subset(iter->model))
                    return;
                ++iter;
            }
            iter = out.insert(iter, {sz, colors});
            ++iter;
            out.erase(std::remove_if(iter, out.end(),
                                     [&](auto& mod) { return mod.model.subset(colors); }),
                      out.end());
            return;
        }
        if (mark fu = cond.inf_unit())
            cond = cond.remove(fu, false);
        if (mark fu = cond.fin_unit()) {
            max_models(cond.remove(fu, true), colors - fu, out);
        } else if (auto [fo, fpart] = cond.fin_one_extract(); fo >= 0) {
            mark fo_m = {(unsigned) fo};
            max_models(fpart.remove(fo_m, true), colors - fo_m, out);
            max_models(cond.remove(fo_m, false), colors, out);
        }
    }
};

class FeasibleTree {
public:
    FeasibleTree(const spot::mtdswa_ptr& mt, const spot::acc_cond& acc)
        : acc_(acc), subsets_(acc) {
        n_ = mt->num_roots();
        succ_.resize(n_);
        col_.resize(n_);
        std::unordered_map<int, std::vector<unsigned>> memo;
        for (unsigned s = 0; s < n_; ++s) {
            succ_[s] = terminals_of(mt->states[s].id(), memo);
            col_[s] = mt->colors[s];
        }
        in_stamp_.assign(n_, 0);
        t_index_.assign(n_, 0);
        t_low_.assign(n_, 0);
        t_on_.assign(n_, 0);
    }

    // The children of the feasible-tree node `node` (a set of colors) in the
    // trap {v | in_trap[v]}.
    std::vector<mark> children_in(const std::vector<char>& in_trap, mark node) {
        std::vector<unsigned> X;
        for (unsigned v = 0; v < n_; ++v)
            if (in_trap[v] && col_[v].subset(node))
                X.push_back(v);
        Search s{acc_.accepting(node), {}, {}};
        if (!X.empty()) {
            // If the colors of X have the node's polarity, the search goes
            // into the subsets right away, as for an SCC with these colors:
            // the cycles of X of the opposite polarity lie within them too.
            // This saves computing the SCCs of X first.
            const mark D = colors_of(X);
            if (acc_.accepting(D) == s.q) {
                for (const mark F : subsets_.of(D))
                    if (auto XF = states_within(X, F); !XF.empty())
                        max_opposite_cycles(XF, s);
            } else {
                max_opposite_cycles(X, s);
            }
        }
        return maximal(std::move(s.out));
    }

    // Color sets whose maximal subsets of opposite polarity the search has
    // computed.
    size_t opposite_subsets_computed() const { return subsets_.computed(); }

private:
    unsigned n_ = 0;
    spot::acc_cond acc_;
    OppositeSubsets subsets_;
    std::vector<std::vector<unsigned>> succ_;   // sorted successors
    std::vector<mark> col_;                     // state colors
    // Tarjan's work arrays; in_stamp_ marks the states of the current call.
    std::vector<unsigned> in_stamp_, t_index_, t_low_;
    std::vector<char> t_on_;
    unsigned stamp_ = 0;

    // The state of one children computation.
    struct Search {
        bool q;                                // the node's polarity; candidates
                                               // have the other one
        std::set<std::vector<unsigned>> seen;  // SCCs (sorted states) searched
        std::vector<mark> out;                 // the candidates
    };

    // Sorted terminals below MTBDD node r; each node is computed once.
    static const std::vector<unsigned>&
    terminals_of(int r, std::unordered_map<int, std::vector<unsigned>>& memo) {
        static const std::vector<unsigned> none;
        if (r == 0 || r == 1)   // bddfalse/bddtrue: no successor state
            return none;
        if (auto it = memo.find(r); it != memo.end())
            return it->second;
        std::vector<unsigned> res;
        if (bdd_is_terminal(r)) {
            res.push_back(bdd_get_terminal(r));
        } else {
            const auto& a = terminals_of(bdd_low(r), memo);
            const auto& b = terminals_of(bdd_high(r), memo);
            res.reserve(a.size() + b.size());
            std::set_union(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(res));
        }
        return memo.emplace(r, std::move(res)).first->second;
    }

    // The colors that appear on the states of S.
    mark colors_of(const std::vector<unsigned>& S) const {
        mark u{};
        for (unsigned v : S)
            u |= col_[v];
        return u;
    }

    // The states of S whose colors lie within F.
    std::vector<unsigned> states_within(const std::vector<unsigned>& S, mark F) const {
        std::vector<unsigned> res;
        for (unsigned v : S)
            if (col_[v].subset(F))
                res.push_back(v);
        return res;
    }

    // Iterative Tarjan on the subgraph induced by X; returns the SCCs that
    // contain a cycle.
    std::vector<std::vector<unsigned>> cyclic_sccs(const std::vector<unsigned>& X) {
        ++stamp_;
        for (unsigned v : X) {
            in_stamp_[v] = stamp_;
            t_index_[v] = ~0u;
            t_on_[v] = 0;
        }
        std::vector<std::vector<unsigned>> res;
        std::vector<unsigned> st;
        std::vector<std::pair<unsigned, size_t>> cs;   // DFS stack: state, next successor
        unsigned counter = 0;
        for (unsigned s : X) {
            if (t_index_[s] != ~0u)
                continue;
            t_index_[s] = t_low_[s] = counter++;
            st.push_back(s);
            t_on_[s] = 1;
            cs.push_back({s, 0});
            while (!cs.empty()) {
                unsigned v = cs.back().first;
                if (cs.back().second < succ_[v].size()) {
                    unsigned w = succ_[v][cs.back().second++];
                    if (in_stamp_[w] != stamp_)
                        continue;
                    if (t_index_[w] == ~0u) {
                        t_index_[w] = t_low_[w] = counter++;
                        st.push_back(w);
                        t_on_[w] = 1;
                        cs.push_back({w, 0});
                    } else if (t_on_[w]) {
                        t_low_[v] = std::min(t_low_[v], t_index_[w]);
                    }
                    continue;
                }
                cs.pop_back();
                if (!cs.empty()) {
                    unsigned p = cs.back().first;
                    t_low_[p] = std::min(t_low_[p], t_low_[v]);
                }
                if (t_low_[v] != t_index_[v])
                    continue;
                std::vector<unsigned> comp;
                unsigned w;
                do {
                    w = st.back();
                    st.pop_back();
                    t_on_[w] = 0;
                    comp.push_back(w);
                } while (w != v);
                bool cyclic = comp.size() > 1
                    || std::binary_search(succ_[v].begin(), succ_[v].end(), v);
                if (cyclic)
                    res.push_back(std::move(comp));
            }
        }
        return res;
    }

    // Adds to s.out the colors of the cyclic SCCs of X of the opposite
    // polarity, and searches the other cyclic SCCs within the maximal
    // subsets of their colors of the opposite polarity.
    //
    // Invariant.  For a set of states Y, let R(Y) be the color sets of the
    // opposite polarity that cycles within Y realize; s.out covers R(Y) if
    // each of them lies within a set of s.out.
    //   - Every set added to s.out is in R(X): the colors of a cyclic SCC
    //     are realized by a cycle through all its states.
    //   - On return, s.out covers R(X).  A cycle Z within X of the opposite
    //     polarity lies within a cyclic SCC S of X.  If colors_of(S) has the
    //     opposite polarity, it is added and contains the colors of Z.
    //     Otherwise the colors of Z lie within some F of
    //     subsets_.of(colors_of(S)), so Z lies within states_within(S, F),
    //     and the recursive call on these states covers it.
    //   - The recursion ends: F misses a color of colors_of(S), which some
    //     state of S has, so each recursive call is on fewer states than S.
    //   - An SCC in s.seen was searched earlier in this children computation
    //     and its search has returned (the calls inside it are on fewer
    //     states), so s.out already covers it: skipping it saves work only.
    void max_opposite_cycles(const std::vector<unsigned>& X, Search& s) {
        for (auto& S : cyclic_sccs(X)) {
            const mark D = colors_of(S);
            if (acc_.accepting(D) != s.q) {
                s.out.push_back(D);
                continue;
            }
            std::vector<unsigned> key(S);
            std::sort(key.begin(), key.end());
            if (!s.seen.insert(std::move(key)).second)
                continue;
            for (const mark F : subsets_.of(D))
                if (auto XF = states_within(S, F); !XF.empty())
                    max_opposite_cycles(XF, s);
        }
    }

    // The maximal candidates (one of each set).
    static std::vector<mark> maximal(std::vector<mark> v) {
        std::stable_sort(v.begin(), v.end(), [](mark a, mark b) {
            return a.count() > b.count();
        });
        std::vector<mark> res;
        for (mark c : v) {
            bool dominated = false;
            for (mark r : res)
                if (c.subset(r)) { dominated = true; break; }
            if (!dominated)
                res.push_back(c);
        }
        return res;
    }
};

} // namespace feasible
