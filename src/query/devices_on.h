// The devices of the flat circuit that are on some nets, for the query `devices`. A net goes
// through the ports of the hierarchy, and nodes that a wire joins are one net. A cell is counted
// once for what of the nets comes into it, and all its instances there use that: a supply of a chip
// has millions of devices, and a few thousand of these counts.
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "query/answers.h"
#include "query/signals.h"
#include "spice/count.h"

namespace spice::query {

// A net that a device must have a pin on: any pin, or the one with a name (`g`)
struct AskedPin {
    signal::Net net = 0;
    std::string pin; // in lower case; empty: any
};

class DevicesOn {
  public:
    // Those on each net of `asked` in the instance `scope` and below it, of the kind `kind`
    // (kind_name; empty: every kind). `has_wholes`: a subckt around one device is that device
    // (Spot::is_whole); else a cell as any other one
    DevicesOn(SignalQuestion& question, signal::Place scope, std::vector<AskedPin> asked,
              std::string kind, bool has_wholes = true);

    Count total() { return count(start_); }
    // Their rows, without the first `skip`, up to `most` rows. `at`: the instance `scope`
    void add_rows(const Instance& at, Count skip, std::size_t most, std::vector<DeviceRow>& rows) {
        add_rows(start_, at, skip, most, rows);
    }

    // ---- The same step by step, for somebody who goes through the instances in another way

    static constexpr signal::Place kNowhere = ~signal::Place{0};
    using Names = std::vector<std::string>; // the pins on each net: `s, b`

    // What of the nets is in an instance
    struct Spot {
        CellId cell = 0;
        // The instance, where a net has its home in it or below it. Else kNowhere: all instances of
        // the cell with these nodes are alike.
        signal::Place at = kNowhere;
        std::vector<std::vector<NodeId>> nodes; // by the nets
        // Of the subckt that a PDK has around a device, when its X line is on the nets: the device
        // is on them too where a resistor of the subckt is between it and the net.
        bool is_whole = false;
        RecordKind whole_kind = RecordKind::SubcktCall; // that of the device
        Names whole_pins;                               // of the X line
    };

    const Spot& start() const { return start_; } // in the instance `scope`
    // Two spots with the same key have the same devices on the nets. It begins with the cell
    std::vector<std::uint32_t> key_of(const Spot& spot) const;
    // The lines of the cell that can have something on all the nets, each once: numbers as those of
    // CellPins, the calls behind the devices
    std::vector<std::uint32_t> lines_near(const Spot& spot) const;
    // Whether the line, a device or a call, has a pin on each net, one with the name that was
    // asked. `pins`: null for nobody asks
    bool is_on(const Spot& spot, std::uint32_t line, Names* pins) const;
    // Into the instance that the line of a call makes. False when nothing in it can be on all the
    // nets
    bool enter(const Spot& spot, std::uint32_t line, Names* pins, Spot& below);

  private:
    // Calls `on_device(line)` for the devices of the cell that are on the nets, and then
    // `on_call(line, spot)` for its instances that can have some, in the order of the lines. Each
    // returns false to stop. `pins`: that of the line, or null for nobody asks.
    template <class OnDevice, class OnCall>
    void for_each_line(const Spot& spot, Names* pins, OnDevice on_device, OnCall on_call);
    bool has_name(CellId id, std::uint32_t line, std::uint32_t pin, const std::string& name) const;
    bool is_wanted(CellId id, std::uint32_t line) const;
    bool is_on_way(signal::Place at, std::uint32_t call) const;

    Count count(const Spot& spot);
    void add_rows(const Spot& spot, const Instance& at, Count& skip, std::size_t most,
                  std::vector<DeviceRow>& rows);

    SignalQuestion& q_;
    const signal::CellTables& tables_;
    const std::vector<AskedPin> asked_;
    const std::string kind_;
    const bool has_wholes_;
    // In each instance above the home of a net: the calls that lead to it
    std::map<signal::Place, std::vector<std::uint32_t>> ways_;
    Spot start_;
    std::map<std::vector<std::uint32_t>, Count> counts_; // by what is in a Spot
};

} // namespace spice::query
