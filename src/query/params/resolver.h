// The resolution of the names of one path, for one call: which definition
// of a name wins at a level, and the value of a name, a text or a function
// call, with the nodes of the definitions that gave it.
//
// The scopes of a path are its levels: level 0 is the top level, level `j`
// the instance at the `j`-th place of the path. At level `j` a name can
// have three definitions, tried in this order: the override on the X line
// that makes the instance (`I`), a `.param` in the body of its definition
// (`L`) and a default on its `.subckt` line (`D`), all evaluated at level
// `j`; in the text of `I`, the overridden name itself is looked up at
// level `j-1` (golden `ovr_scope_local`, `ovr_self_local`). At the top
// level only `.param` lines count. GLOBAL (the default of HSPICE) tries
// the levels from the top level down, LOCAL from the instance up; the
// first definition found wins (golden/NOTES.md: `parhier_*`,
// `nested_global`, `nested_local`, `inherit`, `inherit_local`). In one
// scope the last definition of a name wins, also one after the use (golden
// `dup_param`, `func_redef`); a file or `.lib` section read twice counts
// at each place it is read (`inc_once_param_only`, `inc_twice_param_only`,
// `lib_*_param_only`), which the model keeps in the order of the deck. The
// names in the winning text are resolved at the level it is evaluated in,
// not where the name is used (golden `pe_scope_local`).
//
// Which function a call uses is the other half: funcs.h decides it, and
// this class only calls the function that it is given.
//
// Frames. Every evaluation of a text runs in a frame of the graph
// (graph.h): `eval_text` opens one before it hands the tree to the
// evaluator and closes it when the evaluator returns, so the frame on top
// is always the one of the text being evaluated. While it runs, the
// evaluator asks for each name and each call; they resolve the name or
// call the function (which can open and close frames of their own, nested)
// and write what they read into the frame on top: the node of the value
// and what it met. The closed frame goes to the node of the definition
// that was evaluated. A client that wants the nodes of several evaluations
// in one frame opens one with `open_frame`; `eval_word` adds what one word
// read to the frame on top.
//
// Memos. A value is kept twice: by (level, name), which saves the search
// for the winning definition when a name is read again at a level; and by
// (winning definition, level it is evaluated at), which shares one
// evaluation between the names and levels that the same definition wins
// (under GLOBAL a top-level `.param` wins at every level, and is evaluated
// once at level 0). Function calls are kept by (level of the definition,
// name, argument bits). A value whose computation depends on where the
// evaluation started (a cycle, a limit, see `Taint`) is not kept.
//
// Cycles. A definition met again while it is being evaluated closes a
// cycle; each name in it gets the reason of the cycle. When the cycle goes
// through X-line overrides, it closes at an override: of the overrides of
// the level of the outermost override (all on one X line), the first one
// on the line, because HSPICE computes the values passed on a line in the
// order of the line (decks `q_cycle_swap*` of `scripts/hspice_kit`). The
// override where it closes is then computed as a whole one level up (decks
// `q_cycle_pass_*`, `q_cycle_text_*`).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "query/expr/eval.h"
#include "query/model.h"
#include "query/params/budget.h"
#include "query/params/fail.h"
#include "query/params/funcs.h"
#include "query/params/graph.h"
#include "query/params/index.h"
#include "query/params/scope.h"

namespace spice::query {

// Whether a text may call a statistical function directly: HSPICE rejects
// one in an expression of an element line or of a `.model` card (golden
// `stat_direct`, `stat_in_mos`, card kit deck `c_stat_direct`).
enum class Statistical : std::uint8_t { Allowed, Rejected };

// The definition of a name that wins at some level; `param` is null for
// "no definition".
struct Candidate {
    StepKind kind = StepKind::GlobalParam;
    // The level whose scope holds the definition, where its text is
    // evaluated
    std::size_t level = 0;
    DefAt at; // its place in its list
    const ParamDef* param = nullptr;

    // The identity of its evaluation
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
    // The resolution of the names of the path with the scopes `scopes`
    // (the top level first)
    Resolver(const Database& db, std::vector<Scope> scopes);
    Resolver(const Resolver&) = delete;
    Resolver& operator=(const Resolver&) = delete;

    const Database& db() const { return db_; }
    const Scope& scope(std::size_t level) const { return scopes_[level]; }
    std::size_t last_level() const { return scopes_.size() - 1; }
    // The Sym of `m` (which is no parameter of a subckt on an X line), or
    // kNoSym when the deck has no such name
    Sym m() const { return m_; }
    // The work of the call so far (see `Budget`)
    std::uint64_t work() const { return budget_.work(); }

    // The definition of `name` that wins at the level `level`: GLOBAL
    // tries the levels 0 to `level`, LOCAL from `level` down to 0.
    Candidate find(std::size_t level, Sym name);

    // The value of `name` at the level `level`: a memoized value, else the
    // value of the definition that wins, evaluated, with the caveats of
    // the definition, recorded as a node.
    Val resolve(std::size_t level, Sym name);

    // The value of the parameter `param`, evaluated at the level `level`
    Evaluated eval_param(const ParamDef& param, std::size_t level, Statistical statistical,
                         Text text);

    // The value of the expression `text` at the level `level`, with the
    // arguments `args` of a function bound
    Evaluated eval_text(std::string_view text, std::size_t level, const std::vector<Argument>& args,
                        Statistical statistical, Text kind);

    // The value of the word `word` of an element line at the level
    // `level`; the nodes it uses and its caveats go to the frame in
    // progress.
    Outcome eval_word(std::string_view word, std::size_t level);

    // A frame that collects what the evaluations up to `close_frame` use
    void open_frame() { graph_.open(); }
    Frame close_frame() { return graph_.close(); }

    // The answer for `name`, and the caveats of a node (see `Graph`)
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
    // The `.option tnom` of TNOM, or null: also the temperature when the
    // first run has no `.temp` line
    const ParamDef* tnom_option() const { return db_.has_tnom ? &db_.tnom : nullptr; }
    // TNOM: the value of `tnom_option`, else 25
    double tnom() const { return db_.has_tnom && db_.tnom.has_num ? db_.tnom.num : 25.0; }

  private:
    class LevelEnv;

    // A definition being evaluated
    struct Entered {
        DefKey key;
        Sym name;
        bool is_override = false; // an X-line override
    };
    // A function being called: the level of its definition, and its name
    struct Calling {
        std::size_t level;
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

    // The values computed in this call
    std::unordered_map<std::uint64_t, Val> by_name_; // by (level, name)
    std::unordered_map<DefKey, Val, KeyHash> by_def_;
    std::unordered_map<CallKey, Val, KeyHash> by_call_;
    bool has_temperature_ = false;
    Val temperature_;

    // The evaluations in progress, the outermost first: a definition met
    // again is a cycle, a function called again calls itself.
    std::vector<Entered> entered_;
    std::vector<Calling> calling_;
};

} // namespace spice::query
