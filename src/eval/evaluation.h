// One evaluation: the value of a parameter or of an expression at a level.
//
// A name is read at the level that defines it (`parhier`). A text that reads
// its own name takes it at the level above (golden `ovr_self_local`,
// `body_self_ref_global`), and a passed value whose text loops back to it is
// evaluated, as a whole, at the level above. A level keeps the values and
// errors it computes, but no loop, call too deep or restart: those depend on
// where the evaluation started.
//
// Chains of any length: past kMaxChain names at one level or kMaxEvalDepth
// of nesting, the evaluation stops at the next name (Stop::Kind::Restart).
// The outermost evaluation computes that name first with an empty stack
// (`settle`) and its level keeps it, so the next attempt gets further. There
// are finitely many names, so this ends.
//
// With a Trace, the evaluation keeps its own values in place of those of the
// levels, so that each step is seen once. The steps and values of an attempt
// that stopped for a restart are dropped; those of `settle` are kept.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "eval/expr.h"
#include "eval/math.h"
#include "eval/scope_data.h"
#include "spice/eval.h"

namespace spice {

class Evaluation {
  public:
    // `trace`: null, or where the steps go.
    Evaluation(Mode mode, Trace* trace)
        : mode_(mode), traced_(trace == nullptr ? nullptr : std::make_unique<Traced>(trace)) {}

    // `Evaluation(Mode::Value, trace).text(level, expr, kind)`, out of line:
    // `ParamScope::eval` of a number does not build an evaluation.
    static EvalResult value_of_text(const ScopeData& level, std::string_view expr,
                                    Origin::Kind kind, Trace* trace);

    EvalResult get(const ScopeData& level, std::string_view name);
    // A finite number. `kind`: what the text is (Origin::Kind::Element, ...).
    EvalResult text(const ScopeData& level, std::string_view expr, Origin::Kind kind);
    // Any number, also not finite.
    EvalResult raw_text(const ScopeData& level, std::string_view expr);

  private:
    // Why there is no value.
    struct Stop {
        enum class Kind {
            Fail,        // an error, wherever the evaluation started
            Loop,        // the text of the parameter `name` leads back to it
            CallTooDeep, // the calls of the function `name` nest too deeply
            Restart,     // the parameter `name` is out of reach: see `settle`
        };
        Kind kind = Kind::Fail;
        EvalError error;        // Fail
        std::string name;       // Loop, CallTooDeep, Restart
        std::size_t height = 0; // Restart: the height of the level of `name`
        // Loop: the names followed back to `name`, the innermost first;
        // `closed` once it is back at `name`
        std::vector<std::string> cycle;
        bool closed = false;
    };

    // The function whose body is being evaluated, with its argument values.
    struct Frame {
        const Function* function = nullptr;
        const double* values = nullptr;
        std::size_t call_depth = 0; // how many calls are under way
        // Outside a function body: which instances evaluate the text, for the
        // creation-order rule; null: the rule does not apply.
        const TextUnit* text = nullptr;
    };

    // Parameter values do not change during one evaluation, so one call
    // gives one result.
    struct Call {
        const Function* function;
        std::vector<std::uint64_t> args; // the bits of the values
        bool operator==(const Call& other) const {
            return function == other.function && args == other.args;
        }
    };
    struct CallHash {
        std::size_t operator()(const Call& call) const;
    };

    // What a traced evaluation keeps.
    struct Traced {
        explicit Traced(Trace* trace_) : trace(trace_) {}

        Trace* trace;
        std::size_t depth = 0; // how many Read and Call steps are open
        // The values computed, by level, in place of ScopeData::caches.
        std::unordered_map<const ScopeData*, std::unordered_map<std::string, EvalResult>> values;
        // What was added to `values` and `calls_`, in order, to drop it again.
        std::vector<std::pair<const ScopeData*, std::string>> values_added;
        std::vector<Call> calls_added;
    };
    // How far a traced evaluation got.
    struct Mark {
        std::size_t steps = 0;
        std::size_t values = 0;
        std::size_t calls = 0;
    };

    template <class Compute>
    EvalResult outermost(const ScopeData& level, Compute compute);
    bool settle(const ScopeData& level, std::string far, std::size_t height, EvalError& error);

    bool read(const ScopeData& level, const std::string& key, std::string_view written,
              double& out);
    bool follow(const ScopeData& level, const std::string& key, double& out);
    bool value_of(const ScopeData& level, const Def& def, const TextUnit* text, double& out);
    bool eval_text(const ScopeData& level, std::string_view expr, const TextUnit* text,
                   double& out);
    bool eval_parsed(const ScopeData& level, const Parsed& parsed, const TextUnit* text,
                     double& out);
    bool eval_tree(const ScopeData& level, const Expr& expr, const Frame& frame, double& out);
    bool eval_name(const ScopeData& level, const std::string& name, const Frame& frame,
                   double& out);
    bool eval_compound(const ScopeData& level, const Expr& expr, const Frame& frame, double& out);
    bool eval_chain(const ScopeData& level, const Expr& chain, const Frame& frame, double& out);
    bool call(const ScopeData& level, const Expr& call, const Frame& frame, double& out);
    bool call_user(const ScopeData& level, const Expr& call, const ScopeData& holder,
                   const Function& function, const Frame& frame, double& out);
    bool call_body(const ScopeData& holder, const Def& body, const Frame& frame, double& out);
    bool eval_args(const ScopeData& level, const Expr& call, const Frame& frame,
                   std::vector<double>& values);

    // These set `stop_` and return false.
    bool fail(EvalError error);
    bool fail(EvalError::Kind kind, std::string_view name);
    bool stop(Stop::Kind kind, const std::string& name, std::size_t height = 0);
    bool stop_on(const EvalError& error);
    bool stopped_in_loop_of(const std::string& key) const;
    EvalError error_of_stop() const;

    // Keeps a read `levels` above its reader past kHspiceReadReach
    // (Session::note_read), a step with a trace.
    void note_read(const ScopeData& reader, const std::string& name, std::size_t levels) {
        if (levels <= kHspiceReadReach) return;
        reader.session->note_read(name, levels);
        if (traced_ != nullptr) note_far(name, levels);
    }

    // The trace: these are called only with one.
    void note(TraceStep::Kind kind, const std::string& name);
    void note_far(const std::string& name, std::size_t levels);
    void note_builtin(const std::string& name, const std::vector<double>& args);
    std::size_t open_step(TraceStep::Kind kind, const std::string& name, const Def& def,
                          std::size_t height);
    void close_step(std::size_t at, bool ok, double value);
    Mark mark() const;
    void roll_back(const Mark& mark);

    Mode mode_;
    Stop stop_;
    // The parameters being followed plus the nested expressions (kMaxEvalDepth).
    std::size_t depth_ = 0;
    // The first operation of finite numbers whose result is not, in the text
    // being evaluated (EvalError::detail).
    struct Overflow {
        bool seen = false;
        double x = 0;
        Op op = Op::Add;
        double y = 0;
    };
    Overflow overflow_;
    std::unordered_map<Call, EvalResult, CallHash> calls_;
    std::unique_ptr<Traced> traced_; // null without a trace
};

} // namespace spice
