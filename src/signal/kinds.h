// What a device does to the nets on its pins. The deck tells most of it. Where it does not have the
// PDK, the names do: `X1 d g s b nch_mac w=1u l=30n` is an N transistor, and `X2 a b rppoly_m` a
// resistor. (docs/QUERIES.md, "Following a signal", says which names these are.)
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "spice/circuit.h"

namespace spice::signal {

enum class Does : std::uint8_t {
    Nothing, // a K line
    Switch,  // a transistor: its gate lets the drain and the source meet
    Join,    // R, L: one signal is on both pins
    Couple,  // C
    Clamp,   // a diode
    Hold,    // V, P: it gives its pins their voltage
    Feed,    // I
    Follow,  // E, F, G, H: the first two pins follow the others
    Unknown, // a T, W, S, ... line, and a subckt that the deck does not define
    Cell,    // an instance of a cell that is more than one device (cell_tables.h)
};

struct DeviceKind {
    static constexpr std::uint8_t kNone = 0xFF;

    Does does = Does::Unknown;
    char type = 0; // of a transistor: 'n', 'p', or 0 where nothing tells it
    // The kind of its line. Of an X line that is one device, the kind of that device, and
    // SubcktCall where nothing tells it
    RecordKind line = RecordKind::SubcktCall;
    // The places of its pins among the nodes of its line: the two that meet (the drain and the
    // source, the collector and the emitter), the gate (the base), and the body
    std::uint8_t first = 0;
    std::uint8_t second = 1;
    std::uint8_t gate = kNone;
    std::uint8_t body = kNone;
};

DeviceKind kind_of(const Circuit& circuit, const Device& device);

// `d`, `g`, `s` or `b` for the pin of a transistor at `place`; of a bipolar one `c`, `b`, `e` or
// `s`. Empty for any other pin
std::string_view terminal_name(const DeviceKind& kind, std::size_t place);

// 'n' or 'p' for the name of a transistor in a PDK, else 0. `is_sure`: no other cell has such a
// name (`nch_svt`, `sky130_fd_pr__pfet_01v8`). Else it only could be one (`n18`, `lvtnfet`).
char transistor_type(std::string_view name, bool& is_sure);

// 'p' for the name of a power supply (`VDDIO`), 'n' for that of a ground (`avss`), also of a piece
// of one in an extraction (`n_avss_m3_s`), and 0 for any other, such as a signal about a supply
// (`vdd_ok`)
char supply_type(std::string_view net);

} // namespace spice::signal
