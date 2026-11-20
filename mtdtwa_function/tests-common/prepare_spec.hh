// ltlsynt's preprocessing of a specification, before anything is
// translated (bin/ltlsynt.cc, Spot 2.15.1), for the runners, so that MTDSWA
// gets the same formulas ltlsynt translates:
//   1. simplify the whole formula: the simplification of ltlsynt's defaults
//      --polarity=yes --global-equivalence=yes, with Spot's
//      realizability_simplifier (spot/tl/apcollect.hh), repeated until
//      nothing changes:
//      - polarity: an atomic proposition that occurs only positively or
//        only negatively is fixed: an input to the value that is worse for
//        the system, an output to the value that is better for it;
//      - global equivalence: from top-level invariants G(...&(x->y)&...)
//        it computes classes of equivalent literals and keeps one per
//        class.  Under Mealy semantics an output may be replaced by an
//        equivalent input (it copies it), and two equivalent inputs make
//        the formula false; under Moore semantics no input may be in a
//        class (the formula becomes false if one is).
//      Realizability is preserved.  A strategy for the simplified formula
//      is turned into one for the original with the mapping
//      (realizability_simplifier::patch_mealy); the runners only decide
//      realizability, so they only report it;
//   2. decompose it into parts with disjoint outputs (ltlsynt --decompose,
//      on by default): spot::split_independent_formulas
//      (spot/twaalgos/synthesis.hh) rewrites the formula to expose a
//      top-level conjunction (G and X distributed over &, phi -> (a & b)
//      into (phi -> a) & (phi -> b), and, at the top level only, an
//      assume-guarantee implication split as in Finkbeiner et al., NFM'21),
//      then groups the conjuncts that share an output.  With a single part
//      the formula of step 1 is kept, as ltlsynt does, since the rewriting
//      can make it larger;
//   3. with several parts, simplify each part again.
// Each part is then translated and solved on its own, with its own outputs
// as the controllable propositions.  The specification is realizable iff
// every part is: the parts share no output, so their strategies can run side
// by side (each reads all inputs and sets its own outputs), and a part the
// environment wins is enough for it to win the whole formula, which implies
// every part.  The runners stop at the first unrealizable part, as ltlsynt
// does.  The solver itself is unchanged; this is harness code.
//
// Not done here: ltlsynt also decides some parts without translating them
// (its bypass, try_create_direct_strategy, and obligation synthesis, Spot's
// direct construction of an MTDSWA); every part is translated here.
#pragma once
#include "../solve_el_aut_swa.hh"
#include <spot/tl/apcollect.hh>
#include <spot/tl/formula.hh>
#include <spot/twaalgos/synthesis.hh>
#include <algorithm>
#include <chrono>
#include <sstream>
#include <string>
#include <vector>

struct SpecPart {
    spot::formula f;
    std::vector<std::string> outputs;   // the outputs this part constrains
};

struct PreparedSpec {
    std::vector<SpecPart> parts;
    double simplify_ms = 0;     // steps 1 and 3
    double decompose_ms = 0;    // step 2
    unsigned removed = 0;       // propositions removed by steps 1 and 3
    std::string mapping;        // what they were replaced by:
                                // "o1 := 1, i2 := 0, o3 := o1", or ""
};

// simplify = false skips steps 1 and 3, decompose = false step 2 (one part:
// f with all outputs).  mealy selects the global-equivalence variant of the
// simplification (see above).
inline PreparedSpec
prepare_spec(spot::formula f, const std::vector<std::string>& inputs,
             const std::vector<std::string>& outputs, bool mealy,
             bool simplify, bool decompose)
{
    using Clock = std::chrono::steady_clock;
    auto ms_since = [](Clock::time_point t0) {
        return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    };
    PreparedSpec r;
    auto simp = [&](spot::formula g) {
        auto t0 = Clock::now();
        unsigned opt = spot::realizability_simplifier::polarity
            | (mealy ? spot::realizability_simplifier::global_equiv
                     : spot::realizability_simplifier::global_equiv_moore);
        spot::realizability_simplifier rs(g, inputs, opt);
        spot::formula res = rs.simplified_formula();
        std::ostringstream os;
        for (const auto& [from, from_is_input, to] : rs.get_mapping()) {
            (void) from_is_input;
            os << (r.removed++ ? ", " : "") << from << " := " << to;
        }
        r.mapping += os.str();
        r.simplify_ms += ms_since(t0);
        return res;
    };

    if (simplify)
        f = simp(f);
    if (decompose) {
        auto t0 = Clock::now();
        auto [forms, outs] = spot::split_independent_formulas(f, outputs);
        r.decompose_ms = ms_since(t0);
        if (forms.size() > 1)
            for (size_t i = 0; i < forms.size(); ++i) {
                SpecPart p;
                p.f = simplify ? simp(forms[i]) : forms[i];
                for (const spot::formula& o : outs[i])
                    p.outputs.push_back(o.ap_name());
                r.parts.push_back(std::move(p));
            }
    }
    if (r.parts.empty())
        r.parts.push_back({f, outputs});
    return r;
}

// Solver statistics over several parts: times and sizes add up, except the
// number of acceptance sets (the largest) and the tree kind.
inline void add_swa_stats(SwaSolveStats& sum, const SwaSolveStats& part)
{
    sum.sbacc_ms += part.sbacc_ms;
    sum.setup_ms += part.setup_ms;
    sum.build_ms += part.build_ms;
    sum.graph_ms += part.graph_ms;
    sum.tree_ms += part.tree_ms;
    sum.solve_ms += part.solve_ms;
    sum.attractor_ms += part.attractor_ms;
    sum.search_ms += part.search_ms;
    sum.total_ms += part.total_ms;
    sum.tree = part.tree;
    sum.input_states += part.input_states;
    sum.sbacc_states += part.sbacc_states;
    sum.mtdswa_roots += part.mtdswa_roots;
    sum.graph_nodes += part.graph_nodes;
    sum.acc_sets = std::max(sum.acc_sets, part.acc_sets);
    sum.tree_nodes += part.tree_nodes;
    sum.searches += part.searches;
    sum.recursive_calls += part.recursive_calls;
    sum.attractor_calls += part.attractor_calls;
    sum.attractor_evals += part.attractor_evals;
    sum.attractor_steps += part.attractor_steps;
}
