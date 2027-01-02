// What a name tells: the device that a model or a cell of a PDK is, the size that a parameter is,
// and whether a net is a supply. (What a cell stands for in the end: devices.h)
#pragma once

#include <cstddef>
#include <string_view>

namespace spice::view {

// The name of a model as the lines have it: `nch_svt` for the card `nch_svt.12` of one bin
std::string_view without_bin(std::string_view model);

// What the name of a model or a cell tells of a transistor
struct TransistorName {
    char type = 0; // 'n' or 'p'; 0: nothing
    // `nch_mac`, `sky130_fd_pr__pfet_01v8`: only a transistor has such a name. Else it begins with
    // the letter, as those of most PDKs do (`nlvt_ckt`, `p18`), or has it in a part (`lvtnfet`,
    // `hvp20`, `io_n`): other cells can be called so too.
    bool is_word = false;
};
TransistorName transistor_in(std::string_view name);
// `npn_5`, `ndio_mac`, `nmoscap`, `pwell_res`, `nand2`: such a name is not that of a transistor,
// whatever it begins with
bool is_other_device(std::string_view name);

// What another cell of a PDK is by its name: `rppolywo_m` a resistor, `cfmom_2t` a capacitor; "":
// it does not tell
std::string_view other_device_in(std::string_view cell, std::size_t pins);

bool is_transistor(std::string_view kind);
// What a designer calls it: `NMOS transistor`, `voltage source`, `block`; `element` when it has no
// other name
std::string_view words_for(std::string_view kind);
// An X line that is no device: the kind of one is "", or `instance` when the netlist does not have
// its cell
inline bool is_block(std::string_view kind) { return kind.empty() || kind == "instance"; }

// What a parameter tells of the size of a transistor: `w`, or `wr`, `lr` and `nr` of an RF one,
// `nfin` of a FinFET
enum class Measure { None, Width, Length, Fingers, Fins, Times };
Measure measure_in(std::string_view param);
// Whether it follows from the layout (`ad`, `sa1`): it changes with each extraction, and a PDK has
// more than ten of these on each line of a transistor
bool is_layout(std::string_view param);

// The pins of a transistor or a diode have usual names, in the order of its line: `d` or `drain` is
// the first one of an nmos. The short name of a pin ("": it has none), whether a name is that of
// the pin, and whether it says that the pin belongs in another place
std::string_view usual_pin(std::string_view kind, std::size_t place);
bool is_in_place(std::string_view kind, std::size_t place, std::string_view pin);
bool is_out_of_place(std::string_view kind, std::size_t place, std::string_view pin);

// 'p' for a power supply (`VDDIO`), 'n' for a ground (`vssa`, `0`), 0 for a signal (`vdd_ok`)
char rail_in(std::string_view net);

// What a pin does on its net: `Drives` can give it a voltage (drain, source, emitter, a source),
// `Gates` only listen (a gate, a base, the control of an E or G line)
enum End : std::size_t { Drives, Gates, Passives, Bulks, Unknowns, kEnds };
End end_of(std::string_view kind, std::size_t pin);

} // namespace spice::view
