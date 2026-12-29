// Where what a place asks for is defined, by the rules of the engine, in each
// context of its level:
//   - the subckt of an X line: `find_subckt` along the instance path;
//   - a parameter or a function: the definition that the context's
//     parameters read (`.option parhier`, the values of X lines);
//   - the model of a MOSFET: the cards that the model selection considers
//     (all bins of the name); of another device, the card that it uses, of
//     its type; the value of an R, C or L line is a model as `read_rcl_line`
//     reads it;
//   - a node of an X line: the port of its subckt, when the line has as many
//     nodes as the subckt has ports.
#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include "language/asked.h"
#include "language/reader.h"

namespace spice::language {

// The definitions of what `asked` asks for in `context`
std::vector<Target> find_in(Reader& reader, Context& context, const Asked& asked);

// The definitions of what `asked` asks for in the contexts of its level, the
// first context first, each once
std::vector<Target> definitions(Reader& reader, const Asked& asked);

// Whether `asked` can name another definition in each instance of its level.
// It cannot when no context changes it, nor when it is a subckt whose name the
// deck defines once, at its top level, which every instance sees.
bool depends_on_instance(const Reader& reader, const Asked& asked);

// The definition `def` of the tables
Target target_of(const Reader& reader, std::uint32_t def);

// The port of the cell of `level` that the node `name` is (by `node_key`);
// false if none
bool port_named(Reader& reader, std::uint32_t level, std::string_view name, Target& port);

// The subckt that the X line `line` calls in `context`, when it calls one
// with as many ports as it has nodes
const SubcktDef* callee_in(Context& context, const ElementLine& line);

// The subckts that the X line `line` of `level` instantiates: its bindings in
// the hierarchy facts, else the subckt it calls in each context of its level
std::vector<const SubcktDef*> callees(Reader& reader, std::uint32_t level,
                                      const ElementLine& line);

// An X line and the level that holds it
struct LineAt {
    std::uint32_t level = 0;
    std::uint32_t file = 0;
    const ElementLine* line = nullptr;
};

// The X lines that instantiate `def`, in the order of the files and their
// texts
std::vector<LineAt> lines_calling(Reader& reader, const SubcktDef& def);

// The X lines whose levels `keep(level)` keeps, in the order of the files and
// their texts
std::vector<LineAt> lines_in(Reader& reader, const std::function<bool(std::uint32_t)>& keep);

} // namespace spice::language
