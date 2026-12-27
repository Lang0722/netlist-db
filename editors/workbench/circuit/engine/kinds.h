// What a name tells: the device that a cell of a PDK stands for, the polarity of a model, and
// whether a net is a supply.
#pragma once

#include <cstddef>
#include <string_view>

namespace view {

// The name of a model as the lines have it: `nch_svt` for the card `nch_svt.12` of one bin
std::string_view without_bin(std::string_view model);

// The polarity in the name of a model or a cell: `pmos_rvt`, `nfet_01v8`, `lvtpfet`; 0: none
char polarity_in(std::string_view name);

// In a PDK a device is often an X line, `X1 d g s b nch_mac w=1u l=28n`, of a cell that the netlist
// may not define. Its name tells what it is: `sky130_fd_pr__pfet_01v8`, `lvtnfet`, `rppolywo_m`,
// `cfmom_2t`; a transistor with sizes can also be `n_18_mm`. Returns "" for all other cells.
std::string_view device_in(std::string_view cell, std::size_t pins, bool has_size);

bool is_transistor(std::string_view kind);

// The pins of a transistor or a diode have usual names, in the order of its line: `d` or `drain` is
// the first one of an nmos. The short name of a pin ("": it has none), and whether the name of one
// says that it belongs in another place
std::string_view usual_pin(std::string_view kind, std::size_t place);
bool is_out_of_place(std::string_view kind, std::size_t place, std::string_view pin);

// 'p' for a power supply (`VDDIO`), 'n' for a ground (`vssa`, `0`), 0 for a signal (`vdd_ok`)
char rail_in(std::string_view net);

// What a pin does on its net: `Drives` can give it a voltage (drain, source, emitter, a source),
// `Gates` only listen (a gate, a base, the control of an E or G line)
enum End : std::size_t { Drives, Gates, Passives, Bulks, Unknowns, kEnds };
End end_of(std::string_view kind, std::size_t pin);

} // namespace view
