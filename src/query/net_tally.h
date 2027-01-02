// How many pins a net has in an instance and in those below it, by what they are on. Each cell is
// counted once for each of its nodes, and all its instances use that: a supply of a chip has
// millions of pins, and a few thousand of these counts.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "query/signals.h"
#include "spice/count.h"
#include "text/flat_map.h"

namespace spice::query {

// What a pin is on: a device by its kind and its model, or a cell, and which pin of it
struct PinKind {
    std::string kind;  // as Signals::kind_of; empty for a cell
    std::string model; // as Signals::model_of
    std::string pin;
    bool drives = false; // of a small cell: the pin is an output
};

class NetTally {
  public:
    explicit NetTally(Signals& signals) : signals_(signals), tables_(signals.tables()) {}

    // The pins of one kind, in a cell and below it
    struct Entry {
        std::uint32_t kind = 0; // in `kinds`
        Count count = 0;
        // The first line of the cell that has one, in it or below, with its pin (signal::PinAt)
        std::uint32_t line = 0;
        std::uint32_t pin = 0;
    };
    struct Tally {
        std::vector<Entry> devices;
        // Of the small cells: those that are one step of a trace (signal/blocks.h). The pins of the
        // devices in them are in `devices`.
        std::vector<Entry> cells;
        Count pins = 0;  // of all of `devices`
        Count wires = 0; // the resistors that are a wire of the net; they are in none of these
    };

    // Of the net of a node in a cell. The reference stays good.
    const Tally& of(CellId id, NodeId node);
    const PinKind& kind(std::uint32_t number) const { return kinds_[number]; }

    // The kind of a pin of a line: of a device, or of an instance of a cell
    std::uint32_t kind_at(CellId id, std::uint32_t line, std::uint32_t pin);
    // Null for a line that is no instance of a small cell
    const signal::BlockModel* small_cell(CellId id, std::uint32_t line);

    // The first pin of the kind on the net of `node` in the instance `at`
    signal::PinAt first(signal::Flat& flat, signal::Place at, NodeId node, std::uint32_t kind);

  private:
    Tally count(CellId id, NodeId node);

    Signals& signals_;
    const signal::CellTables& tables_;
    std::vector<PinKind> kinds_;
    std::unordered_map<std::string, std::uint32_t> numbers_; // of `kinds_`, by their texts
    FlatMap known_; // the same, by the model and the pin (kind_at)
    std::unordered_map<std::uint64_t, Tally> tallies_; // by CellId and NodeId
};

} // namespace spice::query
