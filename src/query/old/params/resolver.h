// The resolution of the names of one instance path, for one call: which
// definition of a name wins at a level, and the value of a name, a text or
// a function call, with the graph nodes of the definitions that gave it.
//
// Rules measured on HSPICE: golden/NOTES.md, "Parameters and `parhier`".
// Level 0 is the top level, level `j` the `j`-th instance of the path. At a
// level the X-line override wins over a body `.param`, which wins over a
// `.subckt` default; GLOBAL tries the levels from the top down, LOCAL from
// the instance up. A winning text is evaluated at its own level.
//
// Frames: `eval_text` opens a frame of the graph around each evaluation, so
// the frame on top is always the one of the text being evaluated; names and
// calls write what they read into it.
//
// Memos: a value is kept by (level, name) and by (winning definition, level
// of evaluation), so one definition that wins at many levels is evaluated
// once; calls by (level of the definition, name, argument bits). A value
// whose `Taint` says it depends on where the evaluation started (a cycle, a
// limit) is not kept.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "query/old/expr/eval.h"
#include "query/old/model.h"
#include "query/old/params/budget.h"
#include "query/old/params/fail.h"
#include "query/old/params/funcs.h"
#include "query/old/params/graph.h"
#include "query/old/params/index.h"
#include "query/old/params/scope.h"

namespace spice::query::old {

// Whether a text may call a statistical function directly: HSPICE rejects
// one in an expression of an element line or of a `.model` card (golden
// `stat_direct`, `stat_in_mos`, card kit deck `c_stat_direct`).
enum class Statistical : std::uint8_t { Allowed, Rejected };

// The definition of a name that wins at some level; `param` is null for
// "no definition".
struct Candidate {
    StepKind kind = StepKind::GlobalParam;
    std::size_t level = 0; // whose scope holds the definition and evaluates it
    DefAt at;
    const ParamDef* param = nullptr;

    DefKey key() const { return {at, static_cast<std::uint32_t>(level)}; }
};

// An argument of a `.param` function with its value in a call; the name
// is in lower case.
struct Argument {
    std::string name;
    double value = 0;
};

class Resolver {
  public:
    // `scopes`: the top level first
    Resolver(const Database& db, std::vector<Scope> scopes);
    Resolver(const Resolver&) = delete;
    Resolver& operator=(const Resolver&) = delete;

    const Database& db() const { return db_; }
    const Scope& scope(std::size_t level) const { return scopes_[level]; }
    std::size_t last_level() const { return scopes_.size() - 1; }
    // The Sym of `m` (which is no parameter of a subckt on an X line), or
    // kNoSym when the deck has no such name
    Sym m() const { return m_; }
    std::uint64_t work() const { return budget_.work(); }

    Candidate find(std::size_t level, Sym name);

    // The value of the winning definition of `name`, recorded as a node
    Val resolve(std::size_t level, Sym name);

    Evaluated eval_param(const ParamDef& param, std::size_t level, Statistical statistical,
                         Text text);

    // `args`: the bound arguments of a function body
    Evaluated eval_text(std::string_view text, std::size_t level, const std::vector<Argument>& args,
                        Statistical statistical, Text kind);

    // A word of an element line; what it reads goes to the frame on top.
    Outcome eval_word(std::string_view word, std::size_t level);

    // A frame that collects several evaluations, up to `close_frame`
    void open_frame() { graph_.open(); }
    Frame close_frame() { return graph_.close(); }

    Resolved answer(std::string name, const Outcome& value, const ChainStep* root,
                    const Frame& frame) const {
        return graph_.answer(std::move(name), value, root, frame);
    }
    std::vector<std::string> node_caveats(std::uint32_t node) const {
        return graph_.node_caveats(node);
    }

    // The temperature of the circuit: the first `.temp` value of the
    // first run, else the last `.option tnom` number, else 25 (golden
    // `temper`, `temper_default`).
    Val temperature();
    // The `.option tnom`, or null
    const ParamDef* tnom_option() const { return db_.has_tnom ? &db_.tnom : nullptr; }
    double tnom() const { return db_.has_tnom && db_.tnom.has_num ? db_.tnom.num : 25.0; }

  private:
    class LevelEnv;

    // A definition being evaluated
    struct Entered {
        DefKey key;
        Sym name;
        bool is_override = false; // an X-line override
    };
    struct Calling {
        std::size_t level; // of the definition
        Sym name;
    };
    struct CallKey {
        std::uint32_t level; // of the definition
        Sym name;
        std::vector<std::uint64_t> args; // the bits of the arguments
        bool operator==(const CallKey& other) const {
            return level == other.level && name == other.name && args == other.args;
        }
    };
    struct KeyHash {
        std::size_t operator()(const DefKey& key) const;
        std::size_t operator()(const CallKey& key) const;
    };

    Candidate at_level(std::size_t level, Sym name);
    Val cycle(std::size_t at, Sym name) const;
    Evaluated evaluate(const Candidate& candidate, Sym name);
    std::vector<std::string> definition_caveats(const Candidate& candidate, Sym name);
    Val record(const Candidate& candidate, Sym name, Evaluated evaluated);
    bool rejected_calls(const Expr& expr, std::size_t level, Statistical statistical, Text kind,
                        std::string& why);
    std::string caveat_text(const Caveat& caveat, Frame& frame);
    Env::Called call(std::size_t level, std::string_view name, const std::vector<double>& args,
                     Text kind, double& value, Fail& fail);
    Val call_body(std::size_t level, Sym name, const FuncDef& func,
                  const std::vector<double>& args);

    const Database& db_;
    const std::vector<Scope> scopes_;
    Sym m_ = kNoSym;
    Budget budget_;
    ListIndex index_;
    FuncLookup funcs_;
    Graph graph_;

    std::unordered_map<std::uint64_t, Val> by_name_; // by (level, name)
    std::unordered_map<DefKey, Val, KeyHash> by_def_;
    std::unordered_map<CallKey, Val, KeyHash> by_call_;
    bool has_temperature_ = false;
    Val temperature_;

    // In progress, the outermost first: a definition met again is a cycle,
    // a function called again calls itself.
    std::vector<Entered> entered_;
    std::vector<Calling> calling_;
};

} // namespace spice::query::old
