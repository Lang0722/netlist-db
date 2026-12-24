// What a ParamScope holds: the definitions of one level as written, the
// values computed there, and what all the levels of a hierarchy share.
#pragma once

#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "eval/expr.h"
#include "eval/math.h"
#include "spice/eval.h"

namespace spice {

// What defines a parameter, or the body of a function: a ValueRef with its
// own text.
struct Def {
    bool is_number = true;
    Value::Fault fault = Value::Fault::None;
    bool quoted = false;
    double number = 0;
    std::string expr;
    Origin origin;
    std::size_t place = 0; // of a value passed: its place on the X line, from 1

    static Def of(ValueRef value, const Origin& origin);
};

// Why an expression with a fault has no value.
EvalError fault_error(std::string_view expr, Value::Fault fault);

// The value of a parameter at the level that defines it, or its error.
struct Kept {
    EvalResult value;
    // Of the values passed that it depends on, or is, and that were evaluated
    // above the instance: the last place on the X line. 0: none.
    std::size_t above = 0;
};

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
struct Statements {
    Params params;
    Functions functions;
};

template <class Map>
const typename Map::value_type* find_in(const Map& map, const std::string& key) {
    if (map.empty()) return nullptr; // (most often: no hash of the key)
    auto it = map.find(key);
    return it == map.end() ? nullptr : &*it;
}

// A text parsed once.
struct Parsed {
    std::string text;
    Expr tree;
    // Whether the expression calls a statistical function. HSPICE takes one only as
    // the whole of a value that varies (Expr::Kind::Varied).
    bool calls_statistical = false;
};

// What all the levels of one hierarchy share.
class Session {
  public:
    // The statements of each subckt (ParamScope::keep_shared).
    std::unordered_map<const void*, Statements> shared;
    // Null: each call takes the nearest definition.
    CreationOrder* order = nullptr;

    // Parsed once (parse_expr); it lives as long as the session. Null with
    // `error` when `text` is not valid.
    const Parsed* parse(std::string_view text, EvalError& error, bool can_vary = false);

    // Keeps a read of `name`, `levels` above its reader, past
    // kHspiceReadReach.
    void note_read(const std::string& name, std::size_t levels);
    // By name: how many levels above its reader, at most
    const std::map<std::string, std::size_t>& far_reads() const { return far_reads_; }

    // Keeps a call of the statistical `function` in an expression.
    void note_statistical(const Origin& origin, const std::string& function);
    const std::vector<StatisticalCall>& statistical_calls() const { return statistical_; }

  private:
    // By `can_vary`. The key views the `text` of its value.
    std::unordered_map<std::string_view, std::unique_ptr<Parsed>> parsed_[2];
    std::map<std::string, std::size_t> far_reads_;
    std::vector<StatisticalCall> statistical_;
    std::unordered_set<const char*> statistical_keys_; // where they are written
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
    // The statements of the subckt, which all its instances share (null: none),
    // and those of this level alone, which hide them.
    const Statements* shared = nullptr;
    Statements own;
    Params passed; // the values of the instance line: they hide the statements
    Params swept;  // the values of a sweep: they hide both, but in a condition
    Session* session = nullptr;
    std::unique_ptr<Session> top_session; // of the top level: `session`

    // The values computed at this level, for each Mode.
    mutable std::unordered_map<std::string, Kept> caches[2];

    // The definitions of this level, not one above. Null: none.
    const Params::value_type* param(const std::string& key, Mode mode) const {
        const Params::value_type* found = mode == Mode::Value ? find_in(swept, key) : nullptr;
        if (found == nullptr) found = find_in(passed, key);
        return found != nullptr ? found : declared(key);
    }
    const Params::value_type* declared(const std::string& key) const {
        const Params::value_type* found = find_in(own.params, key);
        return found == nullptr && shared != nullptr ? find_in(shared->params, key) : found;
    }
    const Functions::value_type* function(const std::string& key) const {
        const Functions::value_type* found = find_in(own.functions, key);
        return found == nullptr && shared != nullptr ? find_in(shared->functions, key) : found;
    }
    // For a change of the definitions of the level.
    void forget_values() {
        caches[0].clear();
        caches[1].clear();
    }
};

// The definition of a parameter, at the level that has it.
struct Binding {
    const ScopeData* level = nullptr; // null: no level defines the name
    const Params::value_type* def = nullptr;

    bool operator==(const Binding& other) const {
        return level == other.level && def == other.def;
    }
};

// The definition of `key` that `reader` uses: the `parhier` rule.
Binding find_param(const ScopeData& reader, const std::string& key, Mode mode);

// The function `name` used at `reader`, and the level that holds it.
const Function* find_function(const ScopeData& reader, const std::string& name,
                              const ScopeData*& holder);

} // namespace spice
