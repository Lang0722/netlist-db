// The helpers of the tests of parameter resolution, on the decks that HSPICE
// ran (tests/hspice/; the comments and the texts of the engine call such a
// deck golden) and on small ones.
#pragma once

#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "query_kit.h"

namespace query_golden {

using namespace query_kit;

// The netlist of the deck `name` of tests/hspice/
inline Net golden(const std::string& name) { return load(deck_path(name)); }

// The parameter `name` (any letter case) of `ep`; a test failure, and an
// empty parameter, when there is none
inline Resolved param(const ElementParams& ep, std::string_view name) {
    for (const Resolved& r : ep.params) {
        if (same_letters(r.name, name)) return r;
    }
    ADD_FAILURE() << ep.path << ": no parameter `" << name << "`";
    return Resolved();
}

inline bool has_param(const ElementParams& ep, std::string_view name) {
    return has_named(ep.params, name);
}

// The parameter `name` of the element at `path`
inline Resolved param_of(const Net& net, std::string_view path, std::string_view name) {
    return param(net.resolve_element(path).get(), name);
}

// The value of the parameter `name` of the element at `path`; a test failure
// when it has none
inline double value(const Net& net, std::string_view path, std::string_view name) {
    const Resolved r = param_of(net, path, name);
    EXPECT_TRUE(r.has_value) << path << "." << name << ": unresolved: " << r.unresolved;
    return r.value;
}

// `got` equals `want` to the golden tolerance
inline void approx(double got, double want) {
    EXPECT_TRUE(close_golden(got, want)) << "got " << got << ", want " << want;
}

// Why `r` has no value; a test failure when it has one, or no reason
inline std::string unresolved(const Resolved& r) {
    EXPECT_FALSE(r.has_value) << r.name << " has a value: " << r.value;
    EXPECT_FALSE(r.unresolved.empty()) << r.name << ": no reason";
    return r.unresolved;
}

inline bool caveats_hold(const Resolved& r, std::string_view part) {
    return any_holds(r.caveats, part);
}

// The scopes of the `.param` function calls of the chain of `r` (of the
// function `name` only, when it is not empty)
inline std::vector<std::string> function_scopes(const Resolved& r, std::string_view name = "") {
    std::vector<std::string> scopes;
    for (const ChainStep& step : r.chain) {
        if (step.kind == StepKind::ParamFunction && (name.empty() || step.name == name)) {
            scopes.push_back(step.scope);
        }
    }
    return scopes;
}

// The caveats of `r` hold `part`, or there are none when `part` is empty
inline void expect_caveat(const Resolved& r, std::string_view part, const std::string& where) {
    if (part.empty()) {
        EXPECT_TRUE(r.caveats.empty()) << where << ": " << joined(r.caveats);
    } else {
        EXPECT_TRUE(caveats_hold(r, part)) << where << ": " << joined(r.caveats);
    }
}

// The lines (`file:line`, the file name only) of the Errors `code` of the
// load (of the first page of its diagnostics)
inline std::vector<std::string> error_lines(const Net& net, std::string_view code) {
    std::vector<std::string> lines;
    for (const DiagnosticRow& d : net.diagnostics(std::nullopt).get().items) {
        if (d.code != code || d.level != "error") continue;
        EXPECT_TRUE(d.has_loc) << shown(d);
        lines.push_back(file_name(d.loc.file) + ":" + std::to_string(d.loc.line));
    }
    return lines;
}

} // namespace query_golden
