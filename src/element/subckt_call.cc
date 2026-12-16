// X lines: the nodes, the name of the subckt and `key=value` parameters.
//
//     X1 a b c inv w=1u
//     XI0 A B / INV        CDL writes a `/` before the name of the subckt
#include "element/families.h"
#include "element/shared.h"

namespace spice {

bool read_subckt_call(const Cursor& line, Cursor& c, SubcktCall& x, Failure& failure) {
    if (!read_nodes_params(c, x.nodes, x.params, failure)) return false;
    if (x.nodes.empty()) return failure.set(messages::no_subckt_name());

    // The last word is the name of the subckt.
    x.subckt = x.nodes.back();
    x.nodes.pop_back();
    // CDL: `/INV`, or a lone `/` before the name
    std::string_view name = text_at(line, x.subckt);
    if (name.size() > 1 && name.front() == '/') {
        x.subckt = Span(x.subckt.start + 1, x.subckt.end(), x.subckt.line);
    }
    if (!x.nodes.empty() && text_at(line, x.nodes.back()) == "/") x.nodes.pop_back();
    return true;
}

} // namespace spice
