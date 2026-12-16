// Why a value has none, and what its computation met that makes it depend
// on where the evaluation started (so that it is not memoized).
#pragma once

#include <cstdint>
#include <string>
#include <utility>

#include "query/params/index.h"

namespace spice::query {

// A definition at the level that its text is evaluated at: the identity
// of an evaluation of a name
struct DefKey {
    DefAt at;
    std::uint32_t level = 0;

    bool operator==(const DefKey& other) const { return at == other.at && level == other.level; }
};

// Why a value has none
struct Fail {
    enum class Kind : std::uint8_t {
        Reason, // any reason but the two below
        Cycle,  // a cycle of names
        Limit,  // a limit of the budget of the call stopped the evaluation
    };
    Kind kind = Kind::Reason;
    std::string why; // the reason, as the answers give it
    // Cycle: the X-line override where it closes, when `closes`: the first
    // one on its line among the overrides of the cycle (the resolver
    // evaluates its text one level up). A cycle with no override closes
    // at none.
    bool closes = false;
    DefKey closes_at;

    static Fail reason(std::string why) { return {Kind::Reason, std::move(why), false, {}}; }
    static Fail limit(std::string why) { return {Kind::Limit, std::move(why), false, {}}; }
};

// A value, or why there is none
struct Outcome {
    bool ok = false;
    double number = 0;
    Fail fail; // when not `ok`

    static Outcome of(double number) { return {true, number, {}}; }
    static Outcome failed(Fail fail) { return {false, 0, std::move(fail)}; }
};

// What the computation of a value met: a cycle, or a limit of the budget.
// A value is memoized only when it does not depend on where the
// evaluation started: no limit was met, and it has a value or no cycle
// was met. A value read from a memo met nothing in this computation.
struct Taint {
    bool cycle = false;
    bool limit = false;

    void merge(Taint other) {
        cycle |= other.cycle;
        limit |= other.limit;
    }
    // Whether a value computed with this taint, with a value or not
    // (`ok`), may be memoized
    bool memoizable(bool ok) const { return !limit && (ok || !cycle); }
};

} // namespace spice::query
