// The way of a signal through the gates of a circuit: back to what decides a net, forward to what
// follows it, or from one net to another. Breadth-first, each net once. It stops at registers:
// what the input of a register does is another question. Only when the trace starts at one it goes
// through: back from an output, forward from an input. (The two latches of a flip-flop, when they
// are no block, are one register.)
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "signal/drivers.h"

namespace spice::signal {

struct SignalOptions {
    bool is_forward = false;
    std::uint32_t depth = 20;       // how many gates far; resistors do not count
    bool through_registers = false; // else only the one where the trace starts
    std::size_t most_steps = 200'000;
};

// A net of the trace with one of its drivers
struct SignalStep {
    std::uint32_t step = 0; // from 1
    Net net = 0;
    const Driver* driver = nullptr;
    bool is_register = false; // it follows `from` only through a state (back: one of its inputs)
    Net from = 0;             // forward and on a path: the net before
};

struct SignalEnd {
    enum class Kind : std::uint8_t {
        Register, // back: its output; forward: its input
        Source,   // a V, P or I line
        Outside,  // a port of the subckt where the circuit starts
        Undriven, // back: nothing gives the net a voltage
        Constant, // back: its gates are on supplies
        Inside,   // forward: it goes into a block, and no pin of the block follows it
        Unread,   // forward: nothing follows the net
        Supply,   // forward: it switches or regulates a supply, and all that is on that one follows
        Unknown,  // a line that a signal cannot be followed through
        Depth,    // the trace was not to go on
    };
    Kind kind = Kind::Register;
    Net net = 0;
    PinAt pin;            // of the register, the source, the block or the unknown line
    bool has_pin = false; // false: the net says it
};

struct SignalTrace {
    std::vector<SignalStep> steps;
    std::vector<SignalEnd> ends;
    std::vector<Net> supplies; // that the gates of the trace use, each once
    bool is_cut = false;       // it was too large: it is not whole
};

// Back from a supply it is the way to what makes it. Nobody asks for what is forward of one: that
// is each gate which it feeds.
SignalTrace trace_signal(Drivers& drivers, Net start, const SignalOptions& options);

// The shortest way on which `to` follows `from`; false when there is none within the depth. First
// without a register, then through registers. `found.steps` go from `from` to `to`. Where `from`
// holds a state, the way can start at any net that holds it too.
bool find_way(Drivers& drivers, Net from, Net to, const SignalOptions& options, SignalTrace& found);

} // namespace spice::signal
