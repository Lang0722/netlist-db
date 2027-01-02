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
    // Of a name given twice, the last value, in the place of the first one
    // (deck `elem_dup_kw`); the arguments of a function and the points and
    // coefficients of a controlled source are all kept.
    ElementValues values;
    std::vector<std::string_view> nodes; // as written, in line order
    // The role of each node: `d g s b` then `e1`... (MOSFET), `c b e s`,
    // `p n`, `1 2` (R, C, L, V, I), the ports of the definition an X line
    // binds to when the counts agree, else `n1`...
    std::vector<std::string> roles;
};

// The role of pin `pin` of `line`, which has `nodes` nodes: as
// PathElement::roles. `device`: the kind of `line`, or of an X line that stands
// for a device that of the device (signal::DeviceKind::line). `binds_to`: the
// definition an X line binds to, or null.
std::string pin_role(const ElementLine& line, RecordKind device, std::size_t pin, std::size_t nodes,
                     const SubcktDef* binds_to);

// Why the X line `shown` (as the answer shows it), which calls subckt
// `subckt`, makes no instance: one sentence, which the caller ends
std::string no_instance(const std::string& shown, std::string_view subckt, const CallError& why);
// The same for `line`, bound to `bound` (null: no definition is visible)
std::string no_instance(const std::string& shown, const ElementLine& line, const SubcktDef* bound,
                        const CallError& why);

// The element of `found` (not a parasitic line, not the root).
void read_element(Readers& readers, const FoundPath& found, PathElement& out);

bool is_rcl(RecordKind kind);
// The name of the value of an R, C or L line: `r`, `c` or `l`
const char* value_name(const ElementLine& line);

// An R or C line with its value before its model: what HSPICE does with
// the value (elab/rcl_line.h). Empty for any other line.
std::string unread_value(const PathElement& element);

// An R, C or L line with a model and no value: the value comes from the
// card. Empty when the line has a value or the card is not visible.
std::string value_of_card(const Session& session, const PathElement& element);

// Why the X line at the end of `found` makes no instance (as `no_instance`);
// empty when it makes one, and for any other line
std::string instance_problem(const FoundPath& found);

} // namespace spice::query
