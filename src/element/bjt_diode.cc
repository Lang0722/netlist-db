// Q and D lines:
//     Q1 c b e [s] qmod [area] [OFF] params
//     D1 a k dmod [area [pj]] [OFF] params
// A line with more nodes has an error, and keeps them: extraction tools write the
// diode of a PDK with its substrate (`D1 a k sub dmod`).
#include "element/families.h"
#include "element/shared.h"
#include "element/split_model.h"

namespace spice {

bool read_bjt(Cursor& c, Bjt& q, Failure& failure) {
    std::vector<Span> words;
    if (!read_nodes_params(c, words, q.params, failure)) return false;
    ModelSplit split;
    bool good = split_model(c, words, "a BJT", messages::kBjtNames, 4, split, failure);
    const std::vector<Span>& nodes = split.nodes;
    if (good && (nodes.size() < 3 || nodes.size() > 4)) {
        good = failure.set(messages::node_count("a BJT", "3 or 4", nodes.size()));
    }
    if (nodes.size() < 3) return false;
    q.nc = nodes[0];
    q.nb = nodes[1];
    q.ne = nodes[2];
    if (nodes.size() > 3) q.ns = nodes[3];
    if (nodes.size() > 4) q.extra_nodes.assign(nodes.begin() + 4, nodes.end());
    q.model = split.model;
    q.positional = std::move(split.positional);
    return good;
}

bool read_diode(Cursor& c, Diode& d, Failure& failure) {
    std::vector<Span> words;
    if (!read_nodes_params(c, words, d.params, failure)) return false;
    ModelSplit split;
    bool good = split_model(c, words, "a diode", messages::kDiodeNames, 2, split, failure);
    const std::vector<Span>& nodes = split.nodes;
    if (good && nodes.size() != 2) {
        good = failure.set(messages::node_count("a diode", "2", nodes.size()));
    }
    if (nodes.size() < 2) return false;
    d.nplus = nodes[0];
    d.nminus = nodes[1];
    d.extra_nodes.assign(nodes.begin() + 2, nodes.end());
    d.model = split.model;
    d.positional = std::move(split.positional);
    return good;
}

} // namespace spice
