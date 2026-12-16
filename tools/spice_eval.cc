// spice_eval deck.sp [more files...]
//
// Prints each top-level parameter, one a line in netlist order: `name =
// value` (the shortest form that reads back the same) or `name = error: why`.
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "spice/levels.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "text/chars.h"
#include "text/number_text.h"

namespace {

void print_value(const spice::ParamScope& scope, std::string_view name) {
    spice::EvalResult value = scope.get(name);
    std::string text = value.ok ? spice::exp_text(value.value) : "error: " + value.error.message();
    std::printf("%.*s = %s\n", static_cast<int>(name.size()), name.data(), text.c_str());
}

// In every branch, active or not.
void print_branches(const spice::ParamScope& scope, const spice::Level& level,
                    std::set<std::string>& seen) {
    for (const spice::IfBlock& block : level.blocks) {
        for (const spice::IfBranch& branch : block.branches) {
            for (const auto& param : branch.level.params) {
                std::string_view name = param.text(param->key);
                if (seen.insert(spice::ascii_lower(name)).second) print_value(scope, name);
            }
            print_branches(scope, branch.level, seen);
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::string> paths(argv + 1, argv + argc);
    if (paths.empty()) {
        std::fprintf(stderr, "usage: spice_eval deck.sp [more files...]\n");
        return 2;
    }
    spice::Deck deck = spice::parse_deck(paths);
    spice::Netlist netlist = spice::build_netlist(deck);
    spice::TopLevel top = spice::top_level(netlist);

    std::printf("errors = %s\n", netlist.has_errors ? "true" : "false");
    bool global = top.scope.parhier() == spice::ParHier::Global;
    std::printf("parhier = %s\n", global ? "global" : "local");
    std::set<std::string> seen;
    seen.insert("temper");
    print_value(top.scope, "temper");
    for (const auto& param : netlist.top.params) {
        std::string_view name = param.text(param->key);
        if (seen.insert(spice::ascii_lower(name)).second) print_value(top.scope, name);
    }
    print_branches(top.scope, netlist.top, seen);
    for (const spice::FarRead& far : top.scope.far_reads()) {
        std::printf("far read: %s\n", far.message().c_str());
    }
    return 0;
}
