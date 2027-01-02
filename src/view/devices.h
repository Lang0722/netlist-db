// Which device each line of a circuit stands for. In a PDK a transistor is often a cell: `X1 d g s
// b nch_mac w=1u l=28n`. The netlist may not define it, its text can be encrypted, or it wraps one
// M line and its parasitics. The designer has placed an NMOS all the same, and wants to see one.
//
// What speaks for a transistor: sizes on the X line or as defaults of the cell, ports named `d g s
// b`, a cell with models of its own (no designer writes one), and its name. How many of these it
// takes depends on what the netlist shows of its inside.
#pragma once

#include <array>
#include <cstddef>
#include <string_view>
#include <vector>

#include "elab/circuit_names.h"
#include "view/kinds.h"

namespace spice::view {

class Devices {
  public:
    explicit Devices(const Circuit& circuit);

    // `nmos`, `pmos`, `resistor` ...; "" for a block
    std::string_view kind_of(const Call& call) const;
    std::string_view kind_of(const Cell& cell) const; // as its instances are seen
    // An X line whose cell is not there is `instance`, when it is a block
    std::string_view kind_of(const Device& device) const;

    // Calls `f(line, nodes, kind)` with each device of a cell, then with each call
    template <class F>
    void for_each_part(const Cell& cell, F f) const {
        for_each_list(cell, [&](const auto& list) {
            for (const auto& device : list) f(*device.line, device.nodes, kind_of(device));
        });
        for (const Call& call : cell.calls) f(*call.line, call.nodes, kind_of(call));
    }

  private:
    // 'n' or 'p'; 0: not known
    struct Type {
        char type = 0;
        bool is_sure = false; // by its card, not by its name
    };
    // The transistors in a cell and below it
    struct Inside {
        std::size_t count = 0; // 2: or more
        Type type;             // of the only one, or of all when `is_mixed` is false
        bool is_mixed = false;
        bool is_alone = false; // the cell has nothing but the only one
        bool is_empty = false;
        bool has_blocks = false; // cells that are no device
        // where its pins go out: the numbers of the ports, kNoId when it is not known
        std::array<std::uint32_t, 4> ports{};
    };
    // The kind of the X lines of a cell, without and with sizes on the line
    using Kinds = std::array<std::string_view, 2>;
    struct Missing {
        std::size_t pins = 0;
        Kinds kinds;
    };

    void find_types();
    Inside look_into(const Cell& cell) const;
    bool is_in_place(const Cell& cell, const Inside& inside) const;
    // 0: it is no transistor
    char type_of(const Cell& cell, const Inside& inside, bool has_size) const;
    std::string_view kind_of(const Cell& cell, const Inside& inside, bool has_size) const;

    const Circuit& circuit_;
    std::vector<Type> models_;      // of each model
    std::vector<char> by_supplies_; // of each cell whose name does not tell it
    std::vector<Inside> insides_;   // of each cell
    std::vector<Kinds> cells_;      // of each cell
    // of each cell: the kind of its first instance that has one
    std::vector<std::string_view> usual_;
    std::vector<Missing> missing_; // of the X lines without a cell, by the model that has its name
};

} // namespace spice::view
