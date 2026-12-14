// What a ParamScope holds: the definitions of one level as its lines write them,
// the values computed there, and what all the levels of one hierarchy
// share (Session).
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

// What defines a parameter, or the body of a function
struct Def {
    enum class Kind : std::uint8_t { Number, Expr, Error };
    Kind kind = Kind::Number;
    double number = 0;
    std::string expr;
    std::shared_ptr<const EvalError> error;

    static Def of(ValueRef value);
    static Def of(const EvalResult& value);
};

// A function defined with `.param f(a, b) = 'expr'`
struct Function {
    std::vector<std::string> args; // in lower case
    Def body;
};

// By name in lower case. (An entry of these maps stays in place when others
// are added: an evaluation keeps pointers to them.)
using Params = std::unordered_map<std::string, Def>;
using Functions = std::unordered_map<std::string, Function>;

// The `.param` statements, `.subckt` defaults and functions of a level.
// All the instances of a subckt share one copy (see ParamScope::use_shared): a
// definition added at one level first makes a copy for that level (`own`).
// A null pointer is an empty map.
struct Statements {
    std::shared_ptr<Params> params;
    std::shared_ptr<Functions> functions;
};

// The map behind `shared`, to change it: a copy when others share it.
template <typename Map>
Map& own(std::shared_ptr<Map>& shared) {
    if (!shared) {
        shared = std::make_shared<Map>();
    } else if (shared.use_count() > 1) {
        shared = std::make_shared<Map>(*shared);
    }
    return *shared;
}

// The entry of `key` in `map`, or null.
template <typename Map>
const typename Map::value_type* find_in(const Map& map, const std::string& key) {
    auto it = map.find(key);
    return it == map.end() ? nullptr : &*it;
}
template <typename Map>
const typename Map::value_type* find_in(const std::shared_ptr<Map>& map, const std::string& key) {
    return map ? find_in(*map, key) : nullptr;
}

// What all the levels of one hierarchy share
class Session {
  public:
    // What ParamScope::keep_shared keeps for each subckt
    std::unordered_map<const void*, Statements> shared;

    // The tree of the expression `text`, parsed once. Null with `error`
    // when `text` is not valid. The tree lives as long as the session.
    const Expr* parse(std::string_view text, EvalError& error);

    // Keeps a read of `name`, `levels` above its reader, when it is past
    // kHspiceReadReach.
    void note_read(const std::string& name, std::size_t levels);
    const std::vector<FarRead>& far_reads() const { return far_reads_; }

  private:
    struct Parsed {
        std::string text;
        Expr tree;
    };
    // (the key is the `text` of its value)
    std::unordered_map<std::string_view, std::unique_ptr<Parsed>> parsed_;
    std::vector<FarRead> far_reads_;
};

// One level of the hierarchy
struct ScopeData {
    const ScopeData* parent = nullptr;
    std::size_t height = 0; // how many levels are above this one
    ParHier parhier = ParHier::Global;
    Statements statements;
    Params passed; // the values of the instance line: they hide `statements`
    std::shared_ptr<Session> session;

    // The values of the parameters computed at this level (or the errors
    // that computing them gave), for each Mode.
    mutable std::unordered_map<std::string, EvalResult> caches[2];
    // The parameters whose text this level is evaluating, innermost last.
    // It finds a loop (a name already here), a text that reads its own
    // name (the last name here) and a chain that is too long (its length).
    mutable std::vector<const std::string*> active;

    // Whether this level (not one above) binds the parameter `key`.
    bool binds(const std::string& key) const {
        return find_in(passed, key) != nullptr || find_in(statements.params, key) != nullptr;
    }
    // Forgets the values computed: the definitions of the level change.
    void forget_values() {
        caches[0].clear();
        caches[1].clear();
    }
};

// Where a name is defined
struct Binding {
    const ScopeData* level = nullptr; // null: no level defines the name
    std::size_t levels_above = 0;     // how many levels above the reader
};

// The level whose definition of the parameter `key` is used at `reader`:
// the `parhier` rule.
Binding find_param(const ScopeData& reader, const std::string& key);

// The function `name` that is used at `reader`, and the level that holds
// it. Null when no level defines one.
const Function* find_function(const ScopeData& reader, const std::string& name,
                              const ScopeData*& holder);

// `name` in lower case (ASCII letters).
std::string lower(std::string_view name);

// A key of the form `name(a, b)`: the name of the function and its
// arguments, in lower case. False for any other key.
bool function_key(std::string_view key, std::string& name, std::vector<std::string>& args);

} // namespace spice
