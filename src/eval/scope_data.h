// What a ParamScope holds: the definitions of one level as written, the
// values computed there, and what all the levels of a hierarchy share.
#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "eval/expr.h"
#include "spice/eval.h"

namespace spice {

// What defines a parameter, or the body of a function.
struct Def {
    enum class Kind : std::uint8_t { Number, Expr, Error };
    Kind kind = Kind::Number;
    double number = 0;
    std::string expr;
    std::shared_ptr<const EvalError> error;
    Origin origin;

    // An expression with a fault is its error.
    static Def of(ValueRef value, const Origin& origin);
    static Def of(const EvalResult& value, const Origin& origin);
};

// The result of an expression with a fault: its error.
EvalResult fault_failure(ValueRef value);

// A function defined with `.param f(a, b) = 'expr'`
struct Function {
    std::vector<std::string> args; // in lower case
    Def body;
};

// By name in lower case. An evaluation keeps pointers to the entries, which
// stay in place when others are added.
using Params = std::unordered_map<std::string, Def>;
using Functions = std::unordered_map<std::string, Function>;

// The `.param` statements, `.subckt` defaults and functions of a level.
// The instances of a subckt share one copy (ParamScope::use_shared); a
// definition added at one level copies it first (`own`). Null is empty.
struct Statements {
    std::shared_ptr<Params> params;
    std::shared_ptr<Functions> functions;
};

// The map behind `shared`, to change: copied first when others share it.
template <class Map>
Map& own(std::shared_ptr<Map>& shared) {
    if (!shared) {
        shared = std::make_shared<Map>();
    } else if (shared.use_count() > 1) {
        shared = std::make_shared<Map>(*shared);
    }
    return *shared;
}

template <class Map>
const typename Map::value_type* find_in(const Map& map, const std::string& key) {
    auto it = map.find(key);
    return it == map.end() ? nullptr : &*it;
}
template <class Map>
const typename Map::value_type* find_in(const std::shared_ptr<Map>& map, const std::string& key) {
    return map ? find_in(*map, key) : nullptr;
}

// A text parsed once.
struct Parsed {
    std::string text;
    Expr tree;
    bool calls_statistical = false; // whether a statistical function is called in it
};

// What all the levels of one hierarchy share.
class Session {
  public:
    // What ParamScope::keep_shared keeps for each subckt.
    std::unordered_map<const void*, Statements> shared;
    // Null: each call takes the nearest definition.
    CreationOrder* order = nullptr;

    // Parsed once; it lives as long as the session. Null with `error` when
    // `text` is not valid.
    const Parsed* parse(std::string_view text, EvalError& error);

    // Keeps a read of `name`, `levels` above its reader, when it is past
    // kHspiceReadReach.
    void note_read(const std::string& name, std::size_t levels);
    const std::vector<FarRead>& far_reads() const { return far_reads_; }

  private:
    // The key views the `text` of its value.
    std::unordered_map<std::string_view, std::unique_ptr<Parsed>> parsed_;
    std::vector<FarRead> far_reads_;
};

// One level of the hierarchy.
struct ScopeData {
    const ScopeData* parent = nullptr;
    std::size_t height = 0; // how many levels are above this one
    // The X line that makes this instance and the definition it binds to
    // (null at the top level and for a level that no X line makes).
    const ElementLine* line = nullptr;
    const SubcktDef* def = nullptr;
    ParHier parhier = ParHier::Global;
    Statements statements;
    Params passed; // the values of the instance line: they hide `statements`
    std::shared_ptr<Session> session;

    // The values (or errors) computed at this level, for each Mode.
    mutable std::unordered_map<std::string, EvalResult> caches[2];
    // The parameters whose text this level is evaluating, innermost last:
    // a loop, a text that reads its own name, and a chain too long.
    mutable std::vector<const std::string*> active;

    // This level, not one above.
    bool binds(const std::string& key) const {
        return find_in(passed, key) != nullptr || find_in(statements.params, key) != nullptr;
    }
    // For a change of the definitions of the level.
    void forget_values() {
        caches[0].clear();
        caches[1].clear();
    }
};

struct Binding {
    const ScopeData* level = nullptr; // null: no level defines the name
    std::size_t levels_above = 0;     // how many levels above the reader
};

// The level whose definition of `key` is used at `reader`: the `parhier` rule.
Binding find_param(const ScopeData& reader, const std::string& key);

// The function `name` used at `reader`, the level that holds it, and how
// many levels above the reader that is.
const Function* find_function(const ScopeData& reader, const std::string& name,
                              const ScopeData*& holder, std::size_t& levels_above);

// Splits a key `name(a, b)` in lower case; false for any other key.
bool function_key(std::string_view key, std::string& name, std::vector<std::string>& args);

} // namespace spice
