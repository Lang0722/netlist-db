// The values of HSPICE expressions and parameters, read through a ParamScope
// per level of the hierarchy. Statistical functions give their nominal value.
// Rules measured on HSPICE: golden/NOTES.md, "Parameters and `parhier`",
// "`.param` functions" and "Numbers, units and operators".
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

    // "undefined parameter `w`"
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

// A number, or the text of an expression without its quotes (not copied: it
// must live until the call returns)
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
    // defines a function. A later definition replaces an earlier one.
    void define(std::string_view key, ValueRef value);
    // `.param name(args)='body'`
    void define_function(std::string_view name, const std::vector<std::string_view>& args,
                         std::string_view body);
    // A computed value (or its error), as a `.param` of this level
    void set(std::string_view name, const EvalResult& value);
    // A value passed by an instance line (`X1 a b inv w='2*p'`)
    void pass(std::string_view key, ValueRef value);

    // The definitions of a subckt, shared by all its instances; `id` is the
    // address of its definition. False on the first call for an `id`: the
    // caller then defines the subckt's statements and calls
    // `keep_shared(id)`. True later, with the definitions shared, not copied.
    bool use_shared(const void* id);
    void keep_shared(const void* id);

    // Whether this level (not one above) defines `name`
    bool defines(std::string_view name) const;

    // --- values

    EvalResult get(std::string_view name) const;
    EvalResult eval(ValueRef value) const;
    EvalResult eval_text(std::string_view expr) const;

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
