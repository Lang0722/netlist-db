// The two templates of Navigator that its parts share
#pragma once

#include "navigator.h"

namespace view {

template <class Device>
std::string_view Navigator::device_in(const Device& d) const { // (an X line whose cell is not defined)
    if (d.line->kind() != spice::RecordKind::SubcktCall || d.model == spice::kNoId) return "";
    bool w = false, l = false;
    for (const spice::Param& p : d.params) {
        w = w || spice::equals_ignore_case(p.name, "w");
        l = l || spice::equals_ignore_case(p.name, "l");
    }
    return view::device_in(circuit_.models[d.model].name, d.nodes.size(), w && l);
}

template <class F>
void Navigator::for_each_part(const Cell& cell, F f) const {
    spice::for_each_list(cell, [&](const auto& list) {
        for (const auto& d : list) f(*d.line, d.nodes, kind_of(d));
    });
    for (const Call& call : cell.calls) f(*call.line, call.nodes, device_in(call));
}

} // namespace view
