// What makes HSPICE reject the deck, counted for the note of the expanded
// totals: the totals still count these lines, or leave out what they
// would make.
#pragma once

#include <cstddef>
#include <string>

namespace spice::query {

// The numbers of lines on instance paths that make HSPICE reject the
// deck, and of what the load did not read
struct Rejections {
    // X lines with no visible definition on some instance path:
    std::size_t unresolved = 0;           // HSPICE rejects the deck
    std::size_t unresolved_protected = 0; // a `.prot` region can define the name
    std::size_t unresolved_verilog_a = 0; // the name can be a Verilog-A module, or a model of one
    std::size_t ports = 0;                // X lines whose node count is not the port count
    std::size_t m = 0;                    // lines with `m` <= 0
    std::size_t dups = 0;                 // lines with the name of an earlier line
    std::size_t forms = 0;                // lines of the other forms that HSPICE rejects
    std::size_t connect_ports = 0;        // `.connect` statements of two ports
    std::size_t connect_ground = 0;       // `.connect` statements that replace ground
    std::size_t load_errors = 0;          // Error diagnostics of the load
    std::size_t protected_regions = 0;    // `.prot` regions

    // The note of the expanded totals: what makes them a lower bound,
    // then the caveats, joined by `; `. Empty when there is nothing to
    // say.
    std::string note() const;
};

} // namespace spice::query
