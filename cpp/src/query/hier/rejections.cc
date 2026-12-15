#include "query/hier/rejections.h"

#include <vector>

#include "query/show.h"

namespace spice::query {

std::string Rejections::note() const {
    using std::string;
    using std::to_string;
    auto s = [](std::size_t n) { return plural(n, "", "s"); };
    std::vector<string> notes;

    // The X lines with no visible definition: lower bounds, or lines
    // counted as nothing
    if (std::size_t n = unresolved) {
        notes.push_back("lower bound: " + to_string(n) + " `X` line" + s(n) + " " +
                        plural(n, "calls", "call") +
                        " a subckt with no visible definition on some instance paths, and "
                        "HSPICE rejects the deck (diagnostic `unresolved_subckt`); the instances "
                        "they would make are not counted");
    }
    if (std::size_t n = unresolved_protected) {
        notes.push_back("lower bound: " + to_string(n) + " `X` line" + s(n) +
                        " on instance paths " + plural(n, "calls", "call") +
                        " a subckt with no visible definition, which a `.prot` region (not "
                        "parsed) can define (golden `prot_subckt`: HSPICE runs the deck); the "
                        "instances they make are not counted");
    }
    if (std::size_t n = unresolved_verilog_a) {
        notes.push_back(to_string(n) + " `X` line" + s(n) + " on instance paths " +
                        plural(n, "calls", "call") +
                        " a name with no subckt definition, which can be a Verilog-A module "
                        "(`.hdl`) or a model of one (diagnostic `unresolved_subckt`); " +
                        plural(n, "it is", "they are") +
                        " counted neither as subckt instances nor as devices");
    }

    // The lines that make HSPICE reject the deck, and that the totals
    // count
    if (std::size_t n = ports) {
        notes.push_back("caveat: " + to_string(n) + " `X` line" + s(n) + " on instance paths " +
                        plural(n, "has", "have") +
                        " a node count that is not the port count of the subckt " +
                        plural(n, "it calls", "they call") +
                        ", and HSPICE rejects the deck (diagnostic `port_count_mismatch`); " +
                        plural(n, "its", "their") + " instances are counted");
    }
    if (std::size_t n = m) {
        notes.push_back("caveat: " + to_string(n) + " element or `X` line" + s(n) +
                        " on instance paths " + plural(n, "has", "have") +
                        " `m` <= 0, and HSPICE rejects the deck (diagnostic `m_not_positive`); "
                        "they are counted");
    }
    if (std::size_t n = dups) {
        notes.push_back("caveat: " + to_string(n) + " element or `X` line" + s(n) +
                        " on instance paths " + plural(n, "has", "have") +
                        " the name of an earlier line of " + plural(n, "its", "their") +
                        " definition, and HSPICE rejects the deck (diagnostic "
                        "`duplicate_element`); " +
                        plural(n, "it is", "they are") + " counted");
    }
    if (std::size_t n = forms) {
        notes.push_back("caveat: " + to_string(n) + " line" + s(n) + " " +
                        plural(n, "has", "have") +
                        " a form that HSPICE rejects (diagnostics `undefined_param`, "
                        "`override_self`, `statistical_in_element`, `name_then_model`, "
                        "`inductor_model_level`); the counts do not change");
    }
    if (std::size_t n = connect_ports) {
        notes.push_back("caveat: " + to_string(n) + " `.connect` statement" + s(n) +
                        " on instance paths " + plural(n, "joins", "join") + " two ports of " +
                        plural(n, "its", "their") +
                        " subckt, and HSPICE rejects the deck (diagnostic `connect_ports`); the "
                        "counts do not change");
    }
    if (std::size_t n = connect_ground) {
        notes.push_back("caveat: " + to_string(n) + " `.connect` statement" + s(n) +
                        " on instance paths " + plural(n, "replaces", "replace") +
                        " ground by another node, and HSPICE rejects the deck (diagnostic "
                        "`connect_ground`); the counts do not change");
    }

    // What the load did not read
    if (std::size_t n = load_errors) {
        notes.push_back("caveat: the load gave " + to_string(n) + " error diagnostic" + s(n) +
                        "; a statement that an error skipped is not counted");
    }
    if (std::size_t n = protected_regions) {
        notes.push_back("caveat: " + to_string(n) + " protected region" + s(n) +
                        " (`.prot`, diagnostic `protected_region`) not parsed; the elements and "
                        "instances inside are not counted");
    }
    return join(notes, "; ");
}

} // namespace spice::query
