// A set of states as a bitset over a fixed universe 0..n-1 (the MTDSWA's
// states), for the sets inside the MTDSWA solver (solve_el_aut_swa.cc): the
// attractors, the recursion and the children search (feasible_tree.hh) use
// word-wise unions, differences and comparisons instead of hash sets, and
// an attractor's result is its working set, with no conversion.  The
// solver converts to StateSet only for its result.
//
// size() counts the bits (one pass over the words).  Binary operations
// need the same universe.
//
// Why not a library type: std::bitset's size is fixed at compile time, and
// the number of states is known only at run time.  std::vector<bool> packs
// the bits into words too, but its interface reaches one bit at a time: no
// word-wise union, difference or count, no iteration over the elements and
// no access to the words.  spot::bitvect has no iteration over the
// elements.  boost::dynamic_bitset has everything used here
// (https://www.boost.org/doc/libs/1_83_0/libs/dynamic_bitset/dynamic_bitset.html)
// but would make Boost a dependency, for no speed: with this interface over
// dynamic_bitset<uint64_t> (Boost 1.83, -O2 -DNDEBUG), the attractors, the
// children search, solve and the whole solver took 0.95-1.04 times as long
// as with this class (medians of 7 alternating runs on 4 SYNTCOMP files,
// overlapping ranges).
#pragma once
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <vector>

class StateBits {
public:
    StateBits() = default;

    // The empty set, or with all = true the whole universe 0..n-1.
    explicit StateBits(unsigned n, bool all = false)
        : n_(n), w_((n + 63) / 64, all ? ~uint64_t(0) : 0)
    {
        if (all)
            trim();
    }

    bool test(unsigned i) const
    {
        assert(i < n_);
        return w_[i >> 6] >> (i & 63) & 1;
    }
    void set(unsigned i)
    {
        assert(i < n_);
        w_[i >> 6] |= uint64_t(1) << (i & 63);
    }

    // The number of elements.
    size_t size() const
    {
        size_t c = 0;
        for (uint64_t x : w_)
            c += __builtin_popcountll(x);
        return c;
    }

    StateBits& operator|=(const StateBits& o)
    {
        assert(n_ == o.n_);
        for (size_t k = 0; k < w_.size(); ++k)
            w_[k] |= o.w_[k];
        return *this;
    }
    // Set difference.
    StateBits& operator-=(const StateBits& o)
    {
        assert(n_ == o.n_);
        for (size_t k = 0; k < w_.size(); ++k)
            w_[k] &= ~o.w_[k];
        return *this;
    }
    friend StateBits operator|(StateBits a, const StateBits& b) { return a |= b; }
    friend StateBits operator-(StateBits a, const StateBits& b) { return a -= b; }

    bool operator==(const StateBits& o) const { return n_ == o.n_ && w_ == o.w_; }
    bool operator!=(const StateBits& o) const { return !(*this == o); }

    // f(i) for every element i, in increasing order.
    template<class F>
    void for_each(F f) const
    {
        for (size_t k = 0; k < w_.size(); ++k)
            for (uint64_t x = w_[k]; x; x &= x - 1)
                f(unsigned(k * 64 + __builtin_ctzll(x)));
    }

private:
    // Clear the bits beyond n_ in the last word.
    void trim()
    {
        if (n_ & 63)
            w_.back() &= (uint64_t(1) << (n_ & 63)) - 1;
    }

    unsigned n_ = 0;
    std::vector<uint64_t> w_;
};
