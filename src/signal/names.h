// What a name tells where the netlist does not say it: which device of a design kit a model or a
// subckt is, which size a parameter is, which pin a port is, and whether a net is a supply.
//
// These are habits of the people who make design kits and netlists, and no rules of HSPICE. So each
// of them can be wrong for a netlist, and what the circuit tells comes before it: see `Kinds`
// (kinds.h) for the devices, and CellTables::supply for the nets. Each habit is written down here,
// once: a reader that needs one asks here (docs/ARCHITECTURE.md, "Where a shared rule goes").
// Letter case never matters.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "spice/tree.h"

namespace spice::signal {

// The name of a model as the lines have it: `nch_svt` for the card `nch_svt.12` of one bin
std::string_view without_bin(std::string_view model);

// The device that a model or a subckt of a design kit is by its name
struct DeviceName {
    // The kind of line that such a device has: Mosfet, Bjt, Resistor, Capacitor, Inductor or Diode.
    // SubcktCall: the name does not tell it
    RecordKind line = RecordKind::SubcktCall;
    char type = 0; // of a transistor: 'n' or 'p'
    // Of a MOSFET: no other cell has such a name (`nch_svt`, `sky130_fd_pr__pfet_01v8`). Else it
    // only begins like one (`n18`, `plvt_ckt`) or has it inside (`lvtnfet`, `hvp20`, `io_n`), and
    // other cells can be called so too
    bool is_sure = false;

    bool is_known() const { return line != RecordKind::SubcktCall; }
};
DeviceName device_in(std::string_view name);

// 'n' or 'p' for the name of the model of an M line, which can only be that of a transistor; 0: it
// does not tell
char transistor_type(std::string_view model);

// What a parameter tells of the size of a transistor: `w`, or `wr`, `lr` and `nr` of an RF one,
// `nfin` of a FinFET
enum class DeviceSize : std::uint8_t { None, Width, Length, Fingers, Fins, Times };
DeviceSize size_in(std::string_view param);
// Whether it follows from the layout (`ad`, `sa1`): it changes with each extraction, and a PDK has
// more than ten of these on each line of a transistor
bool is_layout(std::string_view param);

// The short name of a pin of a device by its place on the line: `d g s b`, `c b e s`, `p n`, and
// `1 2` of what has two pins that are alike. Empty: it has none
std::string_view usual_pin(RecordKind device, std::size_t place);
// The place of the pin that a port with this name is (`drain` of a MOSFET: 0), or kNoPlace: also of
// two pins that are alike, as it does not matter which one comes first
inline constexpr std::size_t kNoPlace = ~std::size_t{0};
std::size_t place_of_pin(RecordKind device, std::string_view port);

// 'p' for the name of a power supply (`VDDIO`), 'n' for that of a ground (`0`, `avss`), also of a
// piece of one in an extraction (`n_avss_m3_s`), and 0 for any other, such as a signal about a
// supply (`vdd_ok`)
char supply_type(std::string_view net);

} // namespace spice::signal
