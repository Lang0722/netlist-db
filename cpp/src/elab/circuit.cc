// The names of the things of a Circuit.
#include "spice/circuit.h"

#include "text/chars.h"

namespace spice {

std::uint64_t Circuit::device_count() const {
    return resistors.size() + capacitors.size() + inductors.size() + voltage_sources.size() +
           current_sources.size() + mosfets.size() + bjts.size() + diodes.size() +
           controlled_sources.size() + mutual_inductors.size() + other_devices.size();
}

const Param* Circuit::find_param(Slice slice, std::string_view name, bool first) const {
    const Param* found = nullptr;
    for (const Param* p = begin(slice); p != end(slice); ++p) {
        if (!equals_ignore_case(p->name, name)) continue;
        if (first) return p;
        found = p;
    }
    return found;
}

std::string Circuit::instance_path(InstanceId instance) const {
    // the names from the instance up to the top level, then in the order
    // of the path
    std::vector<std::string_view> names;
    for (InstanceId at = instance; at != kTopInstance; at = instances[at].parent) {
        names.push_back(instances[at].name);
    }
    std::string path;
    for (std::size_t k = names.size(); k-- > 0;) {
        path.append(names[k]);
        if (k > 0) path.push_back('.');
    }
    return path;
}

namespace {

// `name` in the instance whose path is `path`
std::string under(std::string path, std::string_view name) {
    if (!path.empty()) path.push_back('.');
    path.append(name);
    return path;
}

} // namespace

std::string Circuit::node_name(NodeId node) const {
    return under(instance_path(nodes[node].instance), nodes[node].name);
}

std::string Circuit::device_path(const Device& device) const {
    return under(instance_path(device.instance), device.name());
}

} // namespace spice
