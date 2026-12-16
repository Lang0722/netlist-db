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
#pragma once

#include <cstddef>
#include <cstdint>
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
    explicit Evaluation(Mode mode) : mode_(mode) {}

    EvalResult get(const ScopeData& level, std::string_view name);
    // A finite number.
    EvalResult text(const ScopeData& level, std::string_view expr);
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
    };

    // The function whose body is being evaluated, with its argument values.
    struct Frame {
        const Function* function = nullptr;
        const double* values = nullptr;
        std::size_t call_depth = 0; // how many calls are under way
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

    template <class Compute>
    EvalResult outermost(const ScopeData& level, Compute compute);
    bool settle(const ScopeData& level, std::string far, std::size_t height, EvalError& error);

    bool read(const ScopeData& level, const std::string& key, std::string_view written,
              double& out);
    bool follow(const ScopeData& level, const std::string& key, double& out);
    bool value_of(const ScopeData& level, const Def& def, double& out);
    bool eval_text(const ScopeData& level, std::string_view expr, double& out);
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

    Mode mode_;
    Stop stop_;
    // The parameters being followed plus the nested expressions (kMaxEvalDepth).
    std::size_t depth_ = 0;
    std::unordered_map<Call, EvalResult, CallHash> calls_;
};

} // namespace spice
