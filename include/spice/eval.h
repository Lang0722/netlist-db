// The values of HSPICE expressions and parameters, read through a ParamScope
// per level of the hierarchy, and where each value comes from (a Trace).
// Statistical functions give their nominal value. Rules measured on HSPICE:
// docs/HSPICE.md, "Parameters and `parhier`", "`.param` functions", "Numbers,
// units and operators" and "Built-in and statistical functions".
#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "spice/span.h"
#include "spice/tree.h"

namespace spice {

struct ElementLine; // (spice/netlist.h)
struct SubcktDef;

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
        TooManyCalls,    // an evaluation with too many calls of functions
        // Calls of a `.param` function nested more than kMaxCallDepth deep
        // (src/eval/limits.h): a function that calls itself
        TooDeep,
        // An `X`-line value that reads its own name, which no level above the
        // new instance defines: HSPICE rejects it (deck `ovr_self_global`:
        // "cannot redefine parameter to itself")
        OverrideSelf,
        // A statistical function called directly in an element value or a
        // `.model` card item: HSPICE rejects it (decks `stat_direct`,
        // `stat_in_mos`, `card_stat_direct`: "cannot be defined in expressions
        // directly"). Through a `.param` it is its nominal value.
        Statistical,
        Fault, // a value with a fault of its text (`fault`): HSPICE rejects it
        // A call of a built-in name in a text that the instances, in the order
        // HSPICE creates them, evaluate with a `.param` function of the name
        // and then with none: HSPICE rejects it (deck `func_shadow_more`:
        // "Undefined parameter or function definition")
        FunctionOrder,
    };
    Kind kind = Kind::Undefined;
    Value::Fault fault = Value::Fault::None; // Fault
    // The parameter or the function; Syntax, NotFinite, Fault: the expression
    std::string name;
    // Arguments: how many the function takes. Syntax: what is wrong, and where
    // in the text (`expected a value at offset 3`).
    // Recursive: the names of the loop, each read by the one before it, back
    // to the first one: `a -> b -> a` (empty when not known). NotFinite: the
    // first operation of finite numbers whose result is not, `1e308 * 1e308`
    // (empty when none).
    std::string detail;
    // Arguments: how many were given. TooManyCalls: the most that there can be
    std::size_t found = 0;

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
    bool quoted = false; // `expr` is in quotes as written
    double number = 0;
    std::string_view expr;

    static ValueRef of_number(double number) {
        return ValueRef{true, Value::Fault::None, false, number, {}};
    }
    static ValueRef of_expr(std::string_view expr, Value::Fault fault = Value::Fault::None,
                            bool quoted = false) {
        return ValueRef{false, fault, quoted, 0, expr};
    }
};

// Where a definition is written, or what a text that is evaluated is
struct Origin {
    enum class Kind {
        Param,    // `.param name=value`
        Default,  // `name=value` of a `.subckt` line
        Override, // `name=value` of an `X` line
        Function, // `.param f(a, b)=body`
        // The first value that a sweep or a `.data` block gives to a parameter
        // that no `.param` defines (`top_level`)
        Sweep,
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

// A definition that calls a statistical function in an expression: HSPICE
// rejects the deck. It takes such a function only as the whole value of a
// parameter, with no quotes (decks `stat_*`).
struct StatisticalCall {
    Origin origin;        // the parameter, the value passed or the function
    std::string function; // `agauss`

    std::string message() const;
};

// One step of a traced evaluation
struct TraceStep {
    enum class Kind {
        // A name read: the definition that wins. For `temper`, its origin
        // says where the value comes from (Temp, Tnom or Engine).
        Read,
        Call,       // a call of a `.param` function: its definition
        Nominal,    // `name`, whose value varies (`agauss`, `opt1`), gives its nominal one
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
// by the steps of its text, one deeper. The first step is the name asked for. A
// name is read once per level and a function once per arguments: a later read
// adds no step. In a chain too long for one pass (src/eval/limits.h), the names
// past its end come after the others, at depth 0.
struct Trace {
    std::vector<TraceStep> steps;
};

// The creation-order rule of `.param` functions (decks `func_sticky_local`,
// `func_sticky_ovr_local`, `func_shadow_scope`, `func_shadow_more`): HSPICE
// creates the instances breadth-first. Once an instance evaluated a text that
// calls a function, found no `.param` function of that name below the top level
// and took the top-level one (or the built-in), every instance created after it
// takes that one for the text too. A function body has no such rule (decks
// `sticky_lazy_local`, `builtin_body_global`).

// Which instances evaluate a text
struct TextUnit {
    enum class Kind {
        // Each instance of the definition: an element value, a card item, a
        // condition, the `m` of an X line
        Body,
        // A `.param` or `.subckt` default of `name`: each instance whose X line does
        // not override it (decks `func_sticky_ovr_local`, `sticky_lazy_local`)
        Named,
        // A value of an X line: each instance that the line makes (deck
        // `rcl_quoted_sticky_local`)
        Override,
    };
    Kind kind = Kind::Body;
    std::string_view name; // Named, in lower case
};

// An instance on a path from the top level: the X line that makes it and the
// definition it binds to
struct InstanceStep {
    const ElementLine* line = nullptr;
    const SubcktDef* def = nullptr;
};

// What the instances created before one, that evaluate one of its texts, found
// for a function name
enum class EarlierCalls {
    None,           // no such instance
    AllFound,       // each found a `.param` function of the name below the top level
    FirstFoundNone, // the first one found none
    LaterFoundNone, // the first one found one, a later one none
    Unknown,        // not known: the search went past its limit
};

// The order of the instances of a hierarchy, given by its walk (src/hier/order.h)
class CreationOrder {
  public:
    virtual ~CreationOrder();
    // Whether a definition below the top level defines a `.param` function
    // `name` (in lower case) for which the rule can choose another function
    // than the nearest one
    virtual bool concerns(std::string_view name) const = 0;
    // For the instance at the end of `path` (from the top level down) and
    // its texts of `unit`, about the function `name`
    virtual EarlierCalls earlier(const std::vector<InstanceStep>& path, const TextUnit& unit,
                                 std::string_view name) = 0;
};

// What an expression of an output line or of a measure can read besides the parameters and what
// an element line can read
struct SimulatedNames {
    // Whether `name` is the label of an output, or the result of a measure
    std::function<bool(std::string_view name)> is_result;
    // Of `gmo(m1)`, where nothing defines the function `gmo`: whether the simulator has it
    std::function<bool(std::string_view function, std::string_view name)> is_output;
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

    // An empty level below this one: the instance of `def` that `line` makes
    // (both null for a level that no X line makes)
    ParamScope child(const ElementLine* line = nullptr, const SubcktDef* def = nullptr) const;

    ParHier parhier() const;
    void set_parhier(ParHier parhier);
    // The creation-order rule for this top level and every level below it;
    // `order` must outlive them. Without one, a call takes the nearest
    // definition.
    void set_creation_order(CreationOrder* order);

    // --- what the level defines

    // A `name=value` of a `.param` or `.subckt` line. A later definition
    // replaces an earlier one.
    void define(std::string_view key, ValueRef value, const Origin& origin);
    // `.param name(args)='body'`
    void define_function(std::string_view name, const std::vector<std::string_view>& args,
                         ValueRef body, const Origin& origin);
    // A value passed by an instance line (`X1 a b inv w='2*p'`), in the order
    // of the line
    void pass(std::string_view key, ValueRef value, const Origin& origin);
    // The value that a sweep gives to `key`: it hides the `.param` of this
    // level, and an `.if` condition does not read it (decks `dc_param_if`,
    // `point_undefined_if`)
    void sweep(std::string_view key, ValueRef value, const Origin& origin);

    // The definitions of a subckt, shared by all its instances; `id` is the
    // address of its definition. False on the first call for an `id`: the
    // caller then defines the subckt's statements and calls `keep_shared(id)`.
    // True later. A definition of this level alone hides a shared one.
    bool use_shared(const void* id);
    void keep_shared(const void* id);

    // Whether this level (not one above) defines `name`, but for `sweep`
    bool defines(std::string_view name) const;
    // Where the definition that a read of the parameter `name` here finds is
    // written; for a value that an instance line passes, the declaration of its
    // level when it has one. False when no level defines it.
    bool origin_of(std::string_view name, Origin& origin) const;
    // The same of a `.param` function; null when no level defines it
    const Origin* function_origin(std::string_view name) const;
    // The definition of `name` at this level, also where a read of `name` finds that of another
    // level (`parhier`): its value, and where it is written. A value passed hides a statement.
    // False when this level has none.
    bool own(std::string_view name, EvalResult& value, Origin& origin) const;

    // --- values

    // A `trace` gets the steps of the evaluation, also of the values that the
    // levels keep. `text`: what the text is; an Element or Card text cannot call
    // a statistical function directly.
    EvalResult get(std::string_view name, Trace* trace = nullptr) const;
    EvalResult eval(ValueRef value, Origin::Kind text = Origin::Kind::Param,
                    Trace* trace = nullptr) const;
    EvalResult eval_text(std::string_view expr, Origin::Kind text = Origin::Kind::Param,
                         Trace* trace = nullptr) const;

    // A value of an element line as a simulator takes it: a number, or, where
    // its text reads what only a simulation knows (`v(a,b)`, `i(v1)`, `time`,
    // `hertz`), `expression`: that text with every parameter as a number and
    // the `.param` functions written out, `1000*(1+(0.5*v(a,b)))`. The result
    // is then ok with no number of its own; else `expression` stays as it is.
    EvalResult eval_for_simulator(ValueRef value, std::string& expression) const;
    // The same for an expression of an output line or of a measure, which can read `names` too.
    // They stay in `expression` as they are. `outputs` gets what the text reads of the
    // simulation: `v(a,b)`, `gmo(m1)`.
    EvalResult eval_for_output(ValueRef value, const SimulatedNames& names,
                               std::string& expression, std::vector<std::string>& outputs) const;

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
    // Those of the definitions read so far, each once, in the order read
    const std::vector<StatisticalCall>& statistical_calls() const;

  private:
    explicit ParamScope(std::unique_ptr<ScopeData> data);

    std::unique_ptr<ScopeData> data_;
};

} // namespace spice
