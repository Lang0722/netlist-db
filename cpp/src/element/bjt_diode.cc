// Q and D lines: the nodes, the model name and the numbers after it (see
// split_model.h), then `key=value` parameters.
//
//     Q1 c b e [s] qmod [area] [OFF] params
//     D1 a k dmod [area [pj]] [OFF] params
#include "element/families.h"
#include "element/split_model.h"
#include "scan/items.h"

namespace spice {

bool read_bjt(const Cursor& line, Cursor& c, Bjt& q, Failure& failure) {
    std::vector<Span> words;
    if (!read_ports_params(c, words, q.params)) return failure.syntax(c);
    ModelSplit split;
    if (!split_model(line, words, "a BJT", messages::kBjtNames, 4, split, failure)) return false;
    std::size_t nodes = split.nodes.size();
    if (nodes < 3 || nodes > 4) {
        return failure.set(messages::node_count("a BJT", "3 or 4", nodes));
    }
    q.nc = split.nodes[0];
    q.nb = split.nodes[1];
    q.ne = split.nodes[2];
    if (nodes == 4) q.ns = split.nodes[3];
    q.model = split.model;
    q.positional = std::move(split.positional);
    return true;
}

bool read_diode(const Cursor& line, Cursor& c, Diode& d, Failure& failure) {
    std::vector<Span> words;
    if (!read_ports_params(c, words, d.params)) return failure.syntax(c);
    ModelSplit split;
    if (!split_model(line, words, "a diode", messages::kDiodeNames, 2, split, failure)) {
        return false;
    }
    if (split.nodes.size() != 2) {
        return failure.set(messages::node_count("a diode", "2", split.nodes.size()));
    }
    d.nplus = split.nodes[0];
    d.nminus = split.nodes[1];
    d.model = split.model;
    d.positional = std::move(split.positional);
    return true;
}

} // namespace spice
