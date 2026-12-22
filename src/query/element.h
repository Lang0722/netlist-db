// The element line that a found path names, as the engine reads it at its
// place on the path: its nodes and the roles of its pins, its model and its
// values (elab/element_values.h). `element_info` and `resolve_element` share
// this reading.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "elab/element_values.h"
#include "hier/path.h"
#include "query/session.h"

namespace spice::query {

struct PathElement {
    const ElementLine* line = nullptr;
    std::size_t level = 0;             // the level of the path that holds it
    const SubcktDef* holder = nullptr; // null: the top level
    InstancePath path;                 // the levels down to the holder
    // Of a name given twice, the later value, in the place of the later one
    // (golden `elem_dup_kw`); the arguments of a function and the points
    // and coefficients of a controlled source are all kept.
    ElementValues values;
    std::vector<std::string_view> nodes; // as written, in line order
    // The role of each node: `d g s b` then `e1`... (MOSFET), `c b e s`,
    // `p n`, `1 2` (R, C, L, V, I), the ports of the definition an X line
    // binds to when the counts agree, else `n1`...
    std::vector<std::string> roles;
};

// The role of pin `pin` of `line`, which has `nodes` nodes: as
// PathElement::roles. `binds_to`: the definition an X line binds to, or null.
std::string pin_role(const ElementLine& line, std::size_t pin, std::size_t nodes,
                     const SubcktDef* binds_to);

// Why the X line `shown` (as the answer shows it), which calls subckt
// `subckt`, makes no instance: one sentence, which the caller ends
std::string no_instance(const std::string& shown, std::string_view subckt,
                        const SelectError& why);
// The same for `line`, bound to `bound` (null: no definition is visible)
std::string no_instance(const std::string& shown, const ElementLine& line, const SubcktDef* bound,
                        const SelectError& why);

// The element of `found` (not a parasitic line, not the root).
void read_element(Readers& readers, const FoundPath& found, PathElement& out);

// An R or C line with its value before its model: what HSPICE does with
// the value (elab/rcl_line.h). Empty for any other line.
std::string unread_value(const PathElement& element);

// An R, C or L line with a model and no value: the value comes from the
// card. Empty when the line has a value or the card is not visible.
std::string value_of_card(Readers& readers, const Session& session, const PathElement& element);

// What the engine cannot read in the element, or what keeps an X line from
// making an instance: a line of a type with no reader, no visible
// definition, a node count that is not the port count, a cycle. `pins`:
// with the words about the names of its pins.
std::vector<std::string> element_problems(const FoundPath& found, bool pins);

} // namespace spice::query
