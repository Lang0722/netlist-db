// One evaluation: the value of a parameter or of an expression at a level.
//
// A name is read at the level that defines it (`parhier`). A text that reads
// its own name takes it at the level above (decks `ovr_self_local`,
// `body_self_ref_global`). HSPICE computes the values of an X line in the order
// of the line, when it makes the instance (decks `ring_*`). A text
// that leads to a loop of values that it has not computed yet is evaluated, as
// a whole, at the level above. Here the first of a loop is evaluated above when
// a text meets the loop, and so is each value before it on the line that
// depends on it. So a value does not depend on where the evaluation started.
//
// A level keeps the values and errors that it computes, but no loop: its error
// names the loop from where the evaluation met it.
//
// Chains of any length: past kMaxEvalNesting, the evaluation stops at the next
// name (`far_`). `outermost` computes that name first, with an empty stack, and
// its level keeps it, so the next attempt gets further. There are finitely many
// names, so this ends.
//
// A trace is a second evaluation, once the levels keep the values: it evaluates
// each text again for its steps. Those of a name past kMaxEvalNesting come
// after the others.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "eval/expr.h"
#include "eval/math.h"
#include "eval/scope_data.h"
#include "spice/eval.h"

namespace spice {

class Evaluation {
  public:
    // `trace`: null, or where the steps go of what an evaluation without one
    // computed before.
    Evaluation(Mode mode, Trace* trace)
        : mode_(mode), traced_(trace == nullptr ? nullptr : std::make_unique<Traced>(trace)) {}

    // The value of a text, with its trace when `trace` is not null, out of
    // line: `ParamScope::eval` of a number does not build an evaluation.
    static EvalResult value_of_text(const ScopeData& level, std::string_view expr,
                                    Origin::Kind kind, Trace* trace);

    EvalResult get(const ScopeData& level, std::string_view name);
    EvalResult get(const Binding& definition);
    // A finite number. `kind`: what the text is (Origin::Kind::Element, ...).
    EvalResult text(const ScopeData& level, std::string_view expr, Origin::Kind kind);
    // ParamScope::eval_for_simulator of a text (reduce.cc)
    EvalResult for_simulator(const ScopeData& level, std::string_view expr,
                             std::string& expression);
    // ParamScope::eval_for_output of a text
    EvalResult for_output(const ScopeData& level, std::string_view expr,
                          const SimulatedNames& names, std::string& expression,
                          std::vector<std::string>& outputs);
    // Any number, also not finite.
    EvalResult raw_text(const ScopeData& level, std::string_view expr);

  private:
    // The function whose body is being evaluated, with its argument values.
    struct Frame {
        const Function* function = nullptr;
        const double* values = nullptr;
        std::size_t call_depth = 0; // how many calls of the text are under way
        std::size_t start = 0;      // `depth_` where the text begins
        // Outside a function body: which instances evaluate the text, for the
        // creation-order rule; null: the rule does not apply.
        const TextUnit* text = nullptr;
    };

    // Parameter values do not change during one evaluation, so one call
    // gives one result. (The instances of a subckt share its functions, but
    // an evaluation reads the levels of one instance path, and a subckt is on
    // a path once.)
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
        // The names whose steps are given
        std::set<std::pair<const ScopeData*, const Params::value_type*>> seen;
        std::vector<Binding> later; // the names past kMaxEvalNesting
    };

    template <class Compute>
    EvalResult outermost(Compute compute);

    Binding param_of(const ScopeData& level, const std::string& key) const;
    bool read(const ScopeData& level, const std::string& key, std::string_view written,
              double& out);
    bool follow(const Binding& at, double& out);
    bool out_of_reach(const Binding& at, const Kept* kept, double& out);
    bool value_above(const Binding& passed, bool loops, double& out);
    bool value_of(const ScopeData& level, const Def& def, const TextUnit* text, double& out);
    const Parsed* parse(const ScopeData& level, const Def& def);
    bool eval_parsed(const ScopeData& level, const Parsed& parsed, const TextUnit* text,
                     double& out);
    bool eval_tree(const ScopeData& level, const Expr& expr, const Frame& frame, double& out);
    bool eval_name(const ScopeData& level, const std::string& name, const Frame& frame,
                   double& out);
    bool eval_chain(const ScopeData& level, const Expr& chain, const Frame& frame, double& out);
    bool call(const ScopeData& level, const Expr& call, const Frame& frame, double& out);
    bool find_callee(const ScopeData& level, const Expr& call, const Frame& frame,
                     const Function*& function, const ScopeData*& holder);
    bool call_builtin(const std::string& name, const std::vector<double>& args, bool varied,
                      double& out);
    bool call_user(const std::string& name, const Function& function, const ScopeData& holder,
                   const std::vector<double>& args, const Frame& frame, double& out);

    // The expression for a simulator (reduce.cc). `args`: those of the function
    // whose body is read.
    EvalResult reduced_text(const ScopeData& level, std::string_view expr,
                            std::string& expression);
    bool reduce(const ScopeData& level, const Expr& expr, const Frame& frame,
                const std::vector<Expr>& args, Expr& out);
    bool reduce_name(const ScopeData& level, const Expr& expr, const Frame& frame,
                     const std::vector<Expr>& args, Expr& out);
    bool reduce_parts(const ScopeData& level, const Expr& expr, const Frame& frame,
                      const std::vector<Expr>& args, Expr& out);
    bool reduce_call(const ScopeData& level, const Expr& call, const Frame& frame,
                     const std::vector<Expr>& args, Expr& out);
    bool to_number(const ScopeData& level, const Frame& frame, Expr& expr);

    // These set `error_` and return false.
    bool fail(EvalError error);
    bool fail(EvalError::Kind kind, std::string_view name);
    bool fail_too_many_calls(std::string_view name, std::size_t limit);
    bool fail_not_finite(const Parsed& parsed);
    bool fail_in_loop(std::size_t first);
    // The value that was kept, or its error.
    bool take(const EvalResult& kept, double& out);
    // Whether the failure depends on where the evaluation started: no level
    // keeps it.
    bool failed_here() const { return far_.level != nullptr || in_loop(); }
    bool in_loop() const {
        return far_.level == nullptr && error_.kind == EvalError::Kind::Recursive;
    }

    // The text being evaluated reads a value of `level` (Kept::above).
    void note_above(const ScopeData& level, std::size_t place) {
        if (!open_.empty() && open_.back().level == &level) above_ = std::max(above_, place);
    }

    // Keeps a read at `holder` past kHspiceReadReach levels above its reader
    // (Session::note_read), a step with a trace.
    void note_read(const ScopeData& reader, const ScopeData& holder, const std::string& name) {
        const std::size_t levels = reader.height - holder.height;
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

    Mode mode_;
    // Why there is no value: the name out of reach `far_` when its level is
    // set, else `error_`.
    Binding far_;
    EvalError error_;
    // Whether the text, not a parameter that it reads, reads what only a
    // simulation knows
    bool simulated_ = false;
    // The names whose texts are being evaluated, innermost last. A text reads
    // names of its level or above, so those of its level are the last ones.
    std::vector<Binding> open_;
    std::size_t above_ = 0; // Kept::above of what the innermost of them read so far
    std::size_t depth_ = 0; // how deeply this nests (kMaxEvalNesting)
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
    std::size_t written_steps_ = 0; // see kMaxWrittenSteps
    // Those of `for_output`, else null
    const SimulatedNames* simulated_names_ = nullptr;
    std::vector<std::string>* outputs_ = nullptr;
    std::unique_ptr<Traced> traced_; // null without a trace
};

} // namespace spice
