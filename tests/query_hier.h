// The helpers of the tests of the hierarchy, the counts, the subcircuit
// queries and the instance paths.
#pragma once

#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "query_kit.h"

namespace query_hier {

using namespace query_kit;

// The diagnostics of level Error or Warning
inline std::vector<DiagnosticRow> problems(const Net& net) {
    std::vector<DiagnosticRow> out;
    for (const DiagnosticRow& d : all_diags(net)) {
        if (d.level != "info") out.push_back(d);
    }
    return out;
}

// Every row of `list_subckts`, by name
inline std::vector<SubcktRow> rows(const Net& net) {
    const Paged<SubcktRow> page = net.list_subckts("", SubcktSort::Name, all_page()).get();
    EXPECT_FALSE(page.has_next);
    return page.items;
}

// The row of `list_subckts` named `name`; a test failure when there is none
inline SubcktRow row(const Net& net, const std::string& name) {
    const Paged<SubcktRow> page = net.list_subckts(name, SubcktSort::Name, all_page()).get();
    for (const SubcktRow& r : page.items) {
        if (r.name == name) return r;
    }
    ADD_FAILURE() << "no row " << name;
    return SubcktRow();
}

inline std::optional<std::uint64_t> copies(const Net& net, const std::string& name) {
    const SubcktRow r = row(net, name);
    return opt(r.has_copies, r.copies);
}

inline std::optional<std::size_t> x_lines(const SubcktRow& r) {
    return opt(r.has_x_lines, r.x_lines);
}

inline ElementInfo info(const Net& net, const std::string& path) {
    const Reply<ElementInfo> reply = net.element_info(path);
    EXPECT_TRUE(reply.ok) << "element_info(" << path << "): " << reply.error.message;
    return reply.answer;
}

// The `binds_to` of `c` (the hierarchy was analysed)
inline std::vector<std::string> binds(const ChildCall& c) {
    EXPECT_TRUE(c.analysed) << c.subckt;
    return c.binds_to;
}

// The expanded total of `kind` (0 when there is none); a test failure when
// the summary has no totals
inline std::uint64_t expanded(const Net& net, std::string_view kind) {
    const Summary s = net.summary();
    EXPECT_TRUE(s.has_expanded) << "expanded device totals: " << s.expanded_note;
    return total_of(s.expanded_devices, kind).value_or(0);
}

inline std::optional<std::uint64_t> expanded_instances(const Summary& s) {
    return opt(s.has_expanded, s.expanded_instances);
}

} // namespace query_hier
