// The nets of a deck through its cells, as the engine keys them: a node is a
// net of its cell by its name in any letter case, every ground name is one
// net, a name of `.global` is one net in every cell that has no port of that
// name, and `.connect` joins nodes of a cell. A net goes on below its cell in
// each subckt that an X line gives it to as a port, and above it, when it is
// a port, in each cell with an X line of its subckt.
//
// The nets are those of the definitions, not of the instance paths: a net of
// a subckt is one net here, for all its instances.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "language/answers.h"

namespace spice::language {

struct Net {
    bool global = false;
    std::uint32_t cell = editor::kNone; // of a net that is not global
    std::string key;                 // node_key (netlist/connect.h)

    bool operator==(const Net& other) const {
        return global == other.global && cell == other.cell && key == other.key;
    }
};

// The net of a node named `name` in `level`
Net net_of(Reader& reader, std::uint32_t level, std::string_view name);

// The net that the word at a place names: a node, a node of an X line, or a
// port on its `.subckt` line. `word`: the word; `name`: as it is written.
bool net_at(Reader& reader, std::uint32_t file, std::size_t offset, Net& net, Span& word,
            std::string& name);

// A place of a file
struct FilePlace {
    std::uint32_t file = 0;
    Span span;
};

// The nodes that name `net` (in every cell for a global net); with `files`,
// those of these files
std::vector<FilePlace> net_places(Reader& reader, const Net& net,
                                  const std::vector<std::uint32_t>* files = nullptr);

// A step of a net through an X line
struct Hop {
    Net net;              // on the other side
    std::string name;     // as written there
    std::string instance; // the name of the X line
    // Down: the subckt that the line calls; up: the cell that holds it
    std::string cell;
    FilePlace at; // down: the port on the `.subckt` line; up: the node of the X line
};

// Where `net` goes on below its cell: for each X line of the cell with a node
// on the net, the port of each subckt it instantiates. `more`: the steps past
// kMaxHops. A global net is the same in every cell: no step.
std::vector<Hop> down(Reader& reader, const Net& net, std::size_t& more);
// Where `net` comes from, when it is a port of its subckt: for each X line
// that instantiates the subckt, the net of its node on the port
std::vector<Hop> up(Reader& reader, const Net& net, std::size_t& more);

// The places of `net` and of the nets below it, at most kMaxPlaces of at
// most kMaxNets nets
std::vector<FilePlace> places_below(Reader& reader, const Net& net);

// What the cell of `net` is, for a reader: `in inv`, `top level of top.sp`,
// `global net`
std::string where_text(Reader& reader, const Net& net);
// The name of the cell of `level`: its subckt, else the document
std::string cell_name(Reader& reader, std::uint32_t level);

} // namespace spice::language
