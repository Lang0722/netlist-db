// The values of HSPICE expressions and parameters.
//
//     spice::ParamScope top(spice::ParHier::Global);
//     top.set("wn", spice::EvalResult::of(1e-6));
//     spice::EvalResult v = top.eval_text("2*wn + 100n");   // 2.1e-6
//
// An expression has HSPICE's syntax: numbers with scale factors (`2.5u`),
// parameters, `+ - * /`, `**` and `^` (power), comparisons, `&&`, `||`,
// `!`, `cond ? a : b`, the built-in functions (`sqrt`, `exp`, `log`, `min`,
// `max`, `pow`, ...) and functions defined with `.param f(x)='...'`. The
// statistical functions (`agauss`, `gauss`, `aunif`, `unif`, `limit`) give
// their nominal value.
//
// A ParamScope holds the parameters of one level of the hierarchy: the top
// level, or one instance of a subckt. A name that several levels define is
// found with HSPICE's rules (measured on HSPICE P-2019.06):
//
// - At one level, a value passed on the instance line hides the `.param`
//   statements of the level, which hide its `.subckt` defaults.
// - `.option parhier=global` (the default) takes the level closest to the
//   top that defines the name; `parhier=local` the level closest to the
//   reader.
// - The text that wins is evaluated at the level that holds it. So the
//   text of a value passed is evaluated in the new instance.
// - A text that reads its own name reads that name at the level above
//   (`w='w*k'`: `w` from above, `k` as usual).
// - A value passed whose text leads back to it through other names is
//   evaluated, as a whole, at the level above. Any other loop is an error.
// - The same order chooses among functions. The names in the body of a
//   function are read at the level that holds the function.
//
// The arithmetic follows HSPICE where it is unusual (see src/eval/math.h):
// two values within a relative 1e-13 are equal, `x/0` is `x*1e28`, the
// argument of `exp` stops at 80, `log(0)` is `log(1e-28)`.
#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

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
    };
    Kind kind = Kind::Undefined;
    // The parameter or the function; Syntax, NotFinite: the expression
    std::string name;
    // Arguments: how many the function takes. Syntax: what is wrong.
    std::string detail;
    std::size_t found = 0; // Arguments: how many were given

    // One sentence for a person: "undefined parameter `w`".
    std::string message() const;
};

// A value, or why there is none
struct EvalResult {
    bool ok = false;
    double value = 0; // when `ok`
    EvalError error;  // when not `ok`

    static EvalResult of(double value);
    static EvalResult failed(EvalError error);
};

// A value of a netlist as the evaluator takes it: a number, or the text of
// an expression (without its quotes). The text is not copied here: it must
// live until the call returns.
struct ValueRef {
    bool is_number = true;
    double number = 0;
    std::string_view expr;

    static ValueRef of_number(double number) { return ValueRef{true, number, {}}; }
    static ValueRef of_expr(std::string_view expr) { return ValueRef{false, 0, expr}; }
};

// Which level is used for a parameter that several levels of the hierarchy
// define (`.option parhier`)
enum class ParHier {
    Global, // the level closest to the top (HSPICE's default)
    Local,  // the level closest to the reader
};

// How many levels above its reader HSPICE finds a parameter or a function.
// This looks like a limit of HSPICE and not a rule, so a value here does
// not follow it: a read past it is kept as a FarRead.
constexpr std::size_t kHspiceReadReach = 31;

// A read of a definition more than kHspiceReadReach levels above its
// reader. HSPICE does not use that definition, so the value here can
// differ from the value that HSPICE simulates.
struct FarRead {
    std::string name;       // the parameter or function, in lower case
    std::size_t levels = 0; // how many levels above the reader, at most

    std::string message() const;
};

struct ScopeData; // (src/eval/scope_data.h)

// The parameters of one level of the hierarchy.
//
// A level below is made with `child`, and keeps a link to this one: this
// ParamScope must live as long as its children. It can be moved (its link
// stays good).
//
// A value that was computed is kept, so `get` and `eval` are fast the
// second time. Every function that changes the definitions of the level
// forgets those values. One hierarchy of levels is for one thread at a
// time.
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

    // An assignment of a `.param` or `.subckt` line: `name=value`. A key
    // of the form `f(a, b)` defines a function. A later definition of a
    // name replaces an earlier one.
    void define(std::string_view key, ValueRef value);
    // `.param name(args)='body'`
    void define_function(std::string_view name, const std::vector<std::string_view>& args,
                         std::string_view body);
    // A parameter with a value (or the error that computing it gave), as a
    // `.param` statement of this level
    void set(std::string_view name, const EvalResult& value);
    // A value passed to this level, as the line of an instance does
    // (`X1 a b inv w='2*p'`)
    void pass(std::string_view key, ValueRef value);

    // The definitions of a subckt, which all its instances share: `id` is
    // a key that stands for the subckt (the address of its definition).
    // The first call for an `id` returns false: the caller then defines
    // the statements of the subckt with `define` and `define_function`,
    // and calls `keep_shared(id)`. A later call returns true, and this
    // level has those definitions without a copy.
    bool use_shared(const void* id);
    void keep_shared(const void* id);

    // Whether this level (not one above) defines `name`
    bool defines(std::string_view name) const;

    // --- values

    // The value of the parameter `name`, read at this level
    EvalResult get(std::string_view name) const;
    EvalResult eval(ValueRef value) const;
    // The value of the expression `expr`
    EvalResult eval_text(std::string_view expr) const;

    // How the parameter `name` is bound, seen from this level: its value
    // (or why it has none) at the level whose definition this level reads.
    // `in_condition`: the value that the condition of an `.if` line reads
    // there, which can be another one (see `condition`). False when no
    // level defines the name. Two levels with the same bindings of the
    // names that an expression reads give it the same value.
    bool binding(std::string_view name, bool in_condition, EvalResult& value) const;

    // Whether the condition `text` of an `.if` or `.elseif` line holds. A
    // condition has its own rules: any value that is not 0 is true, `<`
    // and `>` compare exactly, and it cannot read `temper` or `time`.
    // False with `error` when it cannot be computed.
    bool condition(std::string_view text, bool& holds, EvalError& error) const;

    // The reads past kHspiceReadReach so far, in this level and all the
    // levels of its hierarchy, by name
    std::vector<FarRead> far_reads() const;

  private:
    explicit ParamScope(std::unique_ptr<ScopeData> data);

    std::unique_ptr<ScopeData> data_;
};

} // namespace spice
