#include "query/netkey.h"

#include <algorithm>

#include "text/chars.h"

namespace spice::query {

bool is_ground_name(std::string_view name) {
    return is_one_of(name, {"0", "gnd", "gnd!", "ground"});
}

std::uint32_t net_key(const Database& db, Sym name) {
    return is_ground_name(db.name(name)) ? kGroundKey : name.index;
}

ConnectProblem connect_problem(const Database& db, DefId def, const ConnectDef& connect,
                               Sym& node) {
    const std::vector<Sym>& ports = db.def(def).ports;
    auto is_port = [&](Sym name) {
        return std::find(ports.begin(), ports.end(), name) != ports.end();
    };
    if (net_key(db, connect.node1) == net_key(db, connect.node2)) return ConnectProblem::SameNode;
    if (is_port(connect.node1) && is_port(connect.node2)) return ConnectProblem::TwoPorts;
    for (Sym name : {connect.node1, connect.node2}) {
        if (db.name(name).find('.') != std::string_view::npos) {
            node = name;
            return ConnectProblem::Hierarchical;
        }
    }
    return ConnectProblem::None;
}

} // namespace spice::query
