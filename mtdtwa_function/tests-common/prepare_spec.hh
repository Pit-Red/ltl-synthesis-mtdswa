// ltlsynt's preprocessing of a specification, before anything is
// translated (bin/ltlsynt.cc, Spot 2.15.1), for the runners, so that MTDSWA
// and ltlsynt translate the same formula: the simplification of its
// defaults --polarity=yes --global-equivalence=yes, with Spot's
// realizability_simplifier (spot/tl/apcollect.hh), repeated until nothing
// changes:
//   - polarity: an atomic proposition that occurs only positively or only
//     negatively is fixed: an input to the value that is worse for the
//     system, an output to the value that is better for it;
//   - global equivalence: from top-level invariants G(...&(x->y)&...) it
//     computes classes of equivalent literals and keeps one per class.
//     Under Mealy semantics an output may be replaced by an equivalent
//     input (it copies it), and two equivalent inputs make the formula
//     false; under Moore semantics no input may be in a class (the formula
//     becomes false if one is).
// Realizability is preserved.  A strategy for the simplified formula is
// turned into one for the original with the mapping
// (realizability_simplifier::patch_mealy); the runners only decide
// realizability, so they only report it.
//
// Not done here: ltlsynt also splits a specification into output-disjoint
// parts (--decompose, split_independent_formulas in
// spot/twaalgos/synthesis.hh) and simplifies each part again.
#pragma once
#include <spot/tl/apcollect.hh>
#include <spot/tl/formula.hh>
#include <chrono>
#include <sstream>
#include <string>
#include <vector>

struct PreparedSpec {
    spot::formula f;
    double simplify_ms = 0;
    unsigned removed = 0;       // atomic propositions removed
    std::string mapping;        // "o1 := 1, i2 := 0, o3 := o1", or ""
};

// simplify = false returns f as given.  mealy selects the global-equivalence
// variant (see above).
inline PreparedSpec
prepare_spec(spot::formula f, const std::vector<std::string>& inputs, bool mealy,
             bool simplify)
{
    using Clock = std::chrono::steady_clock;
    PreparedSpec r;
    r.f = f;
    if (!simplify)
        return r;

    auto t0 = Clock::now();
    unsigned opt = spot::realizability_simplifier::polarity
        | (mealy ? spot::realizability_simplifier::global_equiv
                 : spot::realizability_simplifier::global_equiv_moore);
    spot::realizability_simplifier rs(f, inputs, opt);
    r.f = rs.simplified_formula();
    std::ostringstream os;
    for (const auto& [from, from_is_input, to] : rs.get_mapping()) {
        (void) from_is_input;
        os << (r.removed++ ? ", " : "") << from << " := " << to;
    }
    r.mapping = os.str();
    r.simplify_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    return r;
}
