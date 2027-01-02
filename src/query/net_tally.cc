#include "query/net_tally.h"

#include <algorithm>
#include <utility>

#include "text/chars.h"

namespace spice::query {

namespace {

using signal::Does;
using signal::PinAt;
using signal::Place;
using std::size_t;
using std::string;

std::uint64_t key(std::uint32_t a, std::uint32_t b) { return std::uint64_t{a} << 32 | b; }

// The entries of one tally, each kind once
class Entries {
  public:
    explicit Entries(std::vector<NetTally::Entry>& list) : list_(list) {}

    void add(const NetTally::Entry& more) {
        std::uint32_t at = 0;
        if (place_of_.find(more.kind, at)) {
            list_[at].count = add_counts(list_[at].count, more.count);
            return;
        }
        place_of_.insert(more.kind, static_cast<std::uint32_t>(list_.size()));
        list_.push_back(more);
    }

  private:
    std::vector<NetTally::Entry>& list_;
    FlatMap place_of_;
};

// The instances of one cell that have the net on the same pin
struct Alike {
    CellId cell = 0;
    NetTally::Entry first; // with their number
    bool is_small = false;
};

} // namespace

const signal::BlockModel* NetTally::small_cell(CellId id, std::uint32_t line) {
    const signal::CellTable& table = tables_[id];
    if (table.kinds[line].does != Does::Cell) return nullptr;
    const Cell& cell = signals_.circuit().cells[id];
    return signals_.blocks().model(cell.calls[line - table.devices].cell);
}

std::uint32_t NetTally::kind_at(CellId id, std::uint32_t line, std::uint32_t pin) {
    const signal::CellTable& table = tables_[id];
    const Cell& cell = signals_.circuit().cells[id];
    // The pins of lines with one model have the names that their number gives, when the lines have
    // as many. That makes the text once for a supply with a million pins.
    std::uint64_t what = 0;
    if (line >= table.devices) {
        what = key(cell.calls[line - table.devices].cell, pin) | std::uint64_t{1} << 31;
    } else {
        const Device& device = device_at(cell, line);
        const size_t pins = std::min<size_t>(device.nodes.size(), 127);
        const auto letter = static_cast<unsigned char>(ascii_lower(device.name().front()));
        what = key(device.model, std::min(pin, 0xFFFFu) | static_cast<std::uint32_t>(pins) << 16 |
                                     std::uint32_t{letter} << 23);
    }
    std::uint32_t number = 0;
    if (known_.find(what, number)) return number;
    PinKind made;
    const signal::BlockModel* small = small_cell(id, line);
    if (table.kinds[line].does != Does::Cell) made.kind = signals_.kind_of(id, line);
    made.model = signals_.model_of(id, line);
    made.pin = signals_.pin_name(id, line, pin);
    made.drives = small != nullptr && small->pins[pin].drives;
    const string text = made.kind + '\n' + made.model + '\n' + made.pin;
    const auto [place, is_new] =
        numbers_.try_emplace(text, static_cast<std::uint32_t>(kinds_.size()));
    if (is_new) kinds_.push_back(std::move(made));
    known_.insert(what, place->second);
    return place->second;
}

const NetTally::Tally& NetTally::of(CellId id, NodeId node) {
    node = tables_.net_of(id, node);
    const auto known = tallies_.find(key(id, node));
    if (known != tallies_.end()) return known->second;
    Tally made = count(id, node); // (it adds those of the cells below)
    return tallies_.emplace(key(id, node), std::move(made)).first->second;
}

NetTally::Tally NetTally::count(CellId id, NodeId node) {
    const signal::CellTable& table = tables_[id];
    const Cell& cell = signals_.circuit().cells[id];
    Tally tally;
    Entries devices(tally.devices), cells(tally.cells);
    std::vector<Alike> groups;
    FlatMap group_of; // by the cell and its pin
    tables_.for_each_pin(id, node, [&](std::uint32_t line, std::uint32_t pin) {
        if (table.kinds[line].does != Does::Cell) {
            if (tables_.is_wire(id, line)) {
                if (pin == 0) tally.wires = add_counts(tally.wires, 1);
                return;
            }
            devices.add(Entry{kind_at(id, line, pin), 1, line, pin});
            tally.pins = add_counts(tally.pins, 1);
            return;
        }
        const CellId below = cell.calls[line - table.devices].cell;
        std::uint32_t group = 0;
        if (!group_of.find(key(below, pin), group)) {
            group = static_cast<std::uint32_t>(groups.size());
            group_of.insert(key(below, pin), group);
            const bool is_small = small_cell(id, line) != nullptr;
            const std::uint32_t kind = is_small ? kind_at(id, line, pin) : 0;
            groups.push_back(Alike{below, Entry{kind, 0, line, pin}, is_small});
        }
        ++groups[group].first.count;
    });
    for (const Alike& group : groups) {
        const Entry& first = group.first;
        const Tally& below = of(group.cell, first.pin);
        const auto add = [&first](Entries& entries, const std::vector<Entry>& more) {
            for (const Entry& entry : more) {
                entries.add(Entry{entry.kind, multiply_counts(entry.count, first.count), first.line,
                                  first.pin});
            }
        };
        add(devices, below.devices);
        if (group.is_small) {
            cells.add(first);
        } else {
            add(cells, below.cells);
        }
        tally.pins = add_counts(tally.pins, multiply_counts(below.pins, first.count));
        tally.wires = add_counts(tally.wires, multiply_counts(below.wires, first.count));
    }
    return tally;
}

PinAt NetTally::first(signal::Flat& flat, Place at, NodeId node, std::uint32_t kind) {
    const bool is_small = kinds_[kind].kind.empty();
    for (;;) {
        const CellId id = flat.cell_id(at);
        const Tally& tally = of(id, node);
        const std::vector<Entry>& entries = is_small ? tally.cells : tally.devices;
        const auto entry = std::find_if(entries.begin(), entries.end(),
                                        [kind](const Entry& e) { return e.kind == kind; });
        const std::uint32_t devices = tables_[id].devices;
        if (tables_[id].kinds[entry->line].does != Does::Cell ||
            (is_small && small_cell(id, entry->line) != nullptr)) {
            return PinAt{at, entry->line, entry->pin};
        }
        at = flat.child(at, entry->line - devices);
        node = entry->pin;
    }
}

} // namespace spice::query
