// The values of HSPICE expressions and parameters, read through a ParamScope
// per level of the hierarchy, and where each value comes from (a Trace).
// Statistical functions give their nominal value. Rules measured on HSPICE:
// golden/NOTES.md, "Parameters and `parhier`", "`.param` functions",
// "Numbers, units and operators" and "Built-in and statistical functions".
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "spice/span.h"
#include "spice/tree.h"

namespace spice {

// Why a value could not be computed
struct EvalError {
    enum class Kind {
        Undefined,       // a parameter that is not defined
        UnknownFunction, // a function that is not defined
        Arguments,       // a function called with the wrong number of arguments
        Syntax,          // not a valid expression
        Recursive,       // a parameter whose value depends on itself
        NotStatic,       // a value only known during a simulation: `v(node)`, `time`
        NotFinite,       // a result that is not a finite number
        TooManyCalls,    // an evaluation with too many different calls of functions
        // Calls of a `.param` function nested more than kMaxCallDepth deep
        // (src/eval/limits.h): a function that calls itself
        TooDeep,
        // An `X`-line value that reads its own name, which no level above
        // the new instance defines: HSPICE rejects it (golden
        // `ovr_self_global`: "cannot redefine parameter to itself")
        OverrideSelf,
        // A statistical function called directly in an element value or a
        // `.model` card item: HSPICE rejects it (golden `stat_direct`,
        // `stat_in_mos`, card kit `c_stat_direct`: "cannot be defined in
        // expressions directly"). Through a `.param` it is its nominal value.
        Statistical,
        Fault, // a value with a fault of its text (`fault`): HSPICE rejects it
    };
    Kind kind = Kind::Undefined;
    Value::Fault fault = Value::Fault::None; // Fault
    // The parameter or the function; Syntax, NotFinite, Fault: the expression
    std::string name;
    // Arguments: how many the function takes. Syntax: what is wrong.
    // Recursive: the names of the loop, each read by the one before it, back
    // to the first one: `a -> b -> a` (empty when not known).
    std::string detail;
    std::size_t found = 0; // Arguments: how many were given

    // "undefined parameter `w`"
    std::string message() const;
};

// A value, or why there is none
struct EvalResult {
    bool ok = false;
    double value = 0; // when `ok`
    EvalError error;  // when not `ok`

    static EvalResult of(double value) {
        EvalResult result;
        result.ok = true;
        result.value = value;
        return result;
    }
    static EvalResult failed(EvalError error);
};

// A number, or the text of an expression without its quotes (not copied: it
// must live until the call returns). An expression with a fault has no number.
struct ValueRef {
    bool is_number = true;
    Value::Fault fault = Value::Fault::None;
    double number = 0;
    std::string_view expr;

    static ValueRef of_number(double number) {
        return ValueRef{true, Value::Fault::None, number, {}};
    }
    static ValueRef of_expr(std::string_view expr, Value::Fault fault = Value::Fault::None) {
        return ValueRef{false, fault, 0, expr};
    }
};

// Where a definition is written, or what a text that is evaluated is
struct Origin {
    enum class Kind {
        Param,    // `.param name=value`
        Default,  // `name=value` of a `.subckt` line
        Override, // `name=value` of an `X` line
        Function, // `.param f(a, b)=body`
        Temp,     // `temper`: the first value of a `.temp` line
        Tnom,     // `temper`: `.option tnom`
        Engine,   // a value of the engine, not written: `temper` 25
        Element,  // a value of an element line
        Card,     // an item of a `.model` card
    };
    Kind kind = Kind::Param;
    const SourceFile* file = nullptr; // null: not written in a file
    Span key = Span::none();          // the name
    Span value = Span::none();        // the text of the value
};

// Which level is used for a parameter that several levels of the hierarchy
// define (`.option parhier`)
enum class ParHier {
    Global, // the level closest to the top (HSPICE's default)
    Local,  // the level closest to the reader
};

// How many levels above its reader HSPICE finds a parameter or a function.
// It looks like a limit, not a rule, so it is not followed: a read past it is
// kept as a FarRead.
constexpr std::size_t kHspiceReadReach = 31;

// A read of a definition more than kHspiceReadReach levels above its reader,
// where HSPICE's value can differ
struct FarRead {
    std::string name;       // the parameter or function, in lower case
    std::size_t levels = 0; // how many levels above the reader, at most

    std::string message() const;
};

// One step of a traced evaluation
struct TraceStep {
    enum class Kind {
        // A name read: the definition that wins. For `temper`, its origin
        // says where the value comes from (Temp, Tnom or Engine).
        Read,
        Call,       // a call of a `.param` function: its definition
        Nominal,    // the statistical function `name` gives its nominal value
        Zero,       // `time` or `hertz` (`name`), not defined, read as 0
        OutOfRange, // `asin` or `acos` (`name`) of `args[0]` out of -1..1 gives 0
        FarRead,    // `name` read `levels` levels above, past kHspiceReadReach
    };
    Kind kind = Kind::Read;
    std::size_t depth = 0;    // how many Read and Call steps this one is inside
    std::string name;         // the parameter or the function, in lower case
    Origin origin;            // Read, Call
    std::size_t height = 0;   // Read, Call: the level of the definition, 0 at the top
    EvalResult value;         // Read, Call: the value, or why there is none
    std::vector<double> args; // Call: the values of the arguments; OutOfRange: the one
    std::size_t levels = 0;   // FarRead
};

// What an evaluation reads, depth first: each Read or Call step is followed
// by the steps of its text, one deeper. A name is read once per level and a
// function once per arguments: a later read adds no step. After a chain too
// long for one pass (src/eval/limits.h), the names computed first come
// first, at depth 0.
struct Trace {
    std::vector<TraceStep> steps;
};

struct ScopeData; // (src/eval/scope_data.h)

// The parameters of one level of the hierarchy. It must outlive its children
// (made by `child`), and can be moved. Computed values are cached until the
// level's definitions change. One hierarchy is for one thread at a time.
class ParamScope {
  public:
    // An empty top level
    explicit ParamScope(ParHier parhier);
    ~ParamScope();
    ParamScope(ParamScope&&) noexcept;
    ParamScope& operator=(ParamScope&&) noexcept;

    // An empty level below this one (an instance of a subckt)
    ParamScope child() const;

    ParHier parhier() const;
    void set_parhier(ParHier parhier);

    // --- what the level defines

    // A `name=value` of a `.param` or `.subckt` line; a key `f(a, b)`
    // defines a function (of the origin kind Function). A later definition
    // replaces an earlier one.
    void define(std::string_view key, ValueRef value, const Origin& origin);
    // `.param name(args)='body'`
    void define_function(std::string_view name, const std::vector<std::string_view>& args,
                         ValueRef body, const Origin& origin);
    // A computed value (or its error), as a `.param` of this level
    void set(std::string_view name, const EvalResult& value, const Origin& origin);
    // A value passed by an instance line (`X1 a b inv w='2*p'`)
    void pass(std::string_view key, ValueRef value, const Origin& origin);

    // The definitions of a subckt, shared by all its instances; `id` is the
    // address of its definition. False on the first call for an `id`: the
    // caller then defines the subckt's statements and calls
    // `keep_shared(id)`. True later, with the definitions shared, not copied.
    bool use_shared(const void* id);
    void keep_shared(const void* id);

    // Whether this level (not one above) defines `name`
    bool defines(std::string_view name) const;

    // --- values

    // With a `trace`, it gets the steps of the evaluation, and the values
    // that the levels keep are not used. `text`: what the text is; an
    // Element or Card text cannot call a statistical function directly.
    EvalResult get(std::string_view name, Trace* trace = nullptr) const;
    EvalResult eval(ValueRef value, Origin::Kind text = Origin::Kind::Param,
                    Trace* trace = nullptr) const;
    EvalResult eval_text(std::string_view expr, Origin::Kind text = Origin::Kind::Param,
                         Trace* trace = nullptr) const;

    // The value (or error) of `name` at the level whose definition this level
    // reads; `in_condition`: as an `.if` condition reads it. False when no
    // level defines it. Two levels with the same bindings of the names an
    // expression reads give it the same value.
    bool binding(std::string_view name, bool in_condition, EvalResult& value) const;

    // Whether the `.if`/`.elseif` condition `text` holds: any value but 0 is
    // true, `<` and `>` compare exactly, and `temper` and `time` cannot be
    // read. False with `error` when it cannot be computed.
    bool condition(std::string_view text, bool& holds, EvalError& error) const;

    // The reads past kHspiceReadReach so far in this whole hierarchy, by name
    std::vector<FarRead> far_reads() const;

  private:
    explicit ParamScope(std::unique_ptr<ScopeData> data);

    std::unique_ptr<ScopeData> data_;
};

} // namespace spice
