// The values of a device of the circuit, as the answers name them.
#pragma once

#include <string_view>
#include <type_traits>

#include "spice/circuit.h"

namespace spice::view {

// Calls `f(name, value)` with each one: the parameters of its line, then what is its own, as the
// size of a transistor whose line has it without a name (`l`, `w`), the value of a resistor (`r`),
// the voltage of a source (`dc`, `ac`) and the gain of an E or G line. The value is a number, a
// double, or else its text as it is written, a string_view. Of two with one name the last counts
template <class D, class F>
void for_each_value(const D& device, F f) {
    using Text = std::string_view;
    for (const Param& p : device.params) f(Text(p.name), p.value);
    for (const Expression& e : device.expressions) {
        f(Text(e.name), Text(e.text)); // (`r='1k*(1+v(a))'`)
    }
    if constexpr (std::is_same_v<D, MosfetDevice>) {
        if (device.l > 0 && device.param("l") == nullptr) f(Text("l"), device.l);
        if (device.w > 0 && device.param("w") == nullptr) f(Text("w"), device.w);
    }
    if constexpr (std::is_same_v<D, PassiveDevice>) {
        const RecordKind kind = device.line->kind();
        const char* name = kind == RecordKind::Resistor    ? "r"
                           : kind == RecordKind::Capacitor ? "c"
                                                           : "l";
        if (device.has_value) f(Text(name), device.value);
    }
    if constexpr (std::is_same_v<D, SourceDevice>) {
        if (device.has_dc) f(Text("dc"), device.dc);
        if (device.has_ac) f(Text("ac"), device.ac_mag);
        if (device.has_ac && device.ac_phase != 0) f(Text("acphase"), device.ac_phase);
    }
    if constexpr (std::is_same_v<D, ControlledSourceDevice>) {
        if (device.form == ControlledSourceDevice::Form::Linear && !device.values.empty()) {
            f(Text("gain"), device.values[0]);
        }
    }
    if constexpr (std::is_same_v<D, MutualInductorDevice>) {
        if (device.coupling != 0) f(Text("coupling"), device.coupling);
    }
}

} // namespace spice::view
