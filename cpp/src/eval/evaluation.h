// One evaluation: the value of a parameter or of an expression at a level.
//
// How a read flows. The interpreter (`eval_tree`) meets a name that is not
// an argument of the function being evaluated, and calls `read` at its
// level. `read` finds the level that defines the name (the `parhier` rule).
// A name that no level defines is `pi`, `time` or `hertz`, or undefined. If
// the level is evaluating the text of that very name, the text reads its
// own name: `read` takes the name at the level above. Else `follow` runs at
// the level that defines the name: it uses the value kept there if there is
// one; a name that the level is already evaluating is a loop; else it takes
// the value passed on the instance line, else the `.param` or the default,
// and evaluates that text there (`value_of`). A value passed whose text
// loops back to it is evaluated, as a whole, at the level above. The result
// is kept at the level.
//
// A function of this class returns false when there is no value: `stop_`
// then says why. A loop, a call too deep and a restart are not kept by a
// level: they depend on where the evaluation started. (The same name read
// later, from elsewhere, can have a value.)
//
// Chains of any length. An evaluation that has followed kMaxChain names at
// one level, or that nests deeper than kMaxEvalDepth, gives up at the name
// it was about to follow (Stop::Kind::Restart). The outermost evaluation
// then computes that name first, with an empty stack (`settle`): its value
// is kept, so the next attempt gets further. There are finitely many
// names, so this ends.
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

    // The value of the parameter `name`, read at `level`.
    EvalResult get(const ScopeData& level, std::string_view name);
    // The value of the expression `expr` at `level`: a finite number.
    EvalResult text(const ScopeData& level, std::string_view expr);
    // The value of the expression `expr` at `level`, as it comes.
    EvalResult raw_text(const ScopeData& level, std::string_view expr);

  private:
    // Why there is no value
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

    // Where an expression is evaluated, besides its level: the function
    // that is being evaluated, with the values of its arguments
    struct Frame {
        const Function* function = nullptr;
        const double* values = nullptr;
        std::size_t call_depth = 0; // how many calls are under way
    };

    // One call of a function: the same call gives the same result all
    // through one evaluation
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

    template <typename Compute>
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
    // How deeply the evaluation nests now: the parameters it is following
    // and the expressions inside expressions (see kMaxEvalDepth)
    std::size_t depth_ = 0;
    std::unordered_map<Call, EvalResult, CallHash> calls_;
};

} // namespace spice
