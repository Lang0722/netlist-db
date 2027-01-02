#include "query/net_summary.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "query/net_tally.h"
#include "query/patterns.h"
#include "query/show.h"
#include "query/signals.h"
#include "spice/count.h"
#include "text/flat_map.h"

namespace spice::query {

namespace {

using signal::Does;
using signal::Net;
using signal::Place;
using std::size_t;
using std::string;
using std::string_view;

// The names of lines that are alike take no more letters, or else the row has the first name alone.
constexpr size_t kMostLetters = 200;

using Level = SignalQuestion::Level;

// The lines on the net as rows, each level with its own path
class Parts {
  public:
    Parts(SignalQuestion& question, NetTally& tally)
        : q_(question), signals_(question.signals()), tally_(tally) {}

    // The lines of the level. Of one block alone those in it, with the devices beside it
    Place add(Level level, Net net) {
        for (;;) {
            const std::vector<Line> lines = lines_of(level);
            const auto is_cell = [](const Line& line) { return line.is_cell; };
            const auto block = std::find_if(lines.begin(), lines.end(), is_cell);
            const CellId id = q_.flat().cell_id(level.at);
            const bool goes_in = std::count_if(lines.begin(), lines.end(), is_cell) == 1 &&
                                 tally_.small_cell(id, block->line) == nullptr;
            add_rows(level.at, lines, goes_in);
            if (!goes_in) return level.at;
            const std::uint32_t devices = signals_.tables()[id].devices;
            level.at = q_.flat().child(level.at, block->line - devices);
            level.nodes = q_.nodes_in(level.at, net);
        }
    }
    void add_as_is(const Level& level) { add_rows(level.at, lines_of(level), false); }

    std::vector<NetPart> take() {
        std::stable_sort(rows_.begin(), rows_.end(), [](const NetPart& a, const NetPart& b) {
            return multiply_counts(a.pins, a.count) > multiply_counts(b.pins, b.count);
        });
        return std::move(rows_);
    }

  private:
    struct Line {
        std::uint32_t line = 0;
        std::uint32_t what = 0; // its pins on the net, in `whats_`
        bool is_cell = false;
        bool is_net = false; // it has nothing but the wires of a net (signal::Wires)
    };
    // What lines that are alike have on the net: one pin more than the lines of `before`, by its
    // kind in NetTally, and how many pins of devices all of these are
    struct What {
        std::uint32_t before = 0; // in `whats_`
        std::uint32_t kind = 0;
        Count pins = 0;
    };
    struct LinePin {
        std::uint32_t line = 0;
        std::uint32_t pin = 0;
    };

    std::vector<Line> lines_of(const Level& level) {
        const CellId id = q_.flat().cell_id(level.at);
        std::vector<LinePin> pins;
        for (const NodeId node : level.nodes) {
            signals_.tables().for_each_pin(id, node, [&](std::uint32_t line, std::uint32_t pin) {
                if (!signals_.tables().is_wire(id, line)) pins.push_back(LinePin{line, pin});
            });
        }
        std::stable_sort(pins.begin(), pins.end(),
                         [](const LinePin& a, const LinePin& b) { return a.line < b.line; });
        std::vector<Line> lines;
        for (const LinePin& pin : pins) {
            if (lines.empty() || lines.back().line != pin.line) {
                lines.push_back(line_at(id, pin.line));
            }
            lines.back().what = with_pin(lines.back().what, id, pin);
        }
        return lines;
    }

    Line line_at(CellId id, std::uint32_t number) const {
        const signal::CellTable& table = signals_.tables()[id];
        Line line;
        line.line = number;
        if (table.kinds[number].does == Does::Cell) {
            const CellId below = signals_.circuit().cells[id].calls[number - table.devices].cell;
            line.is_net = signals_.tables().wires(below).is_net;
            line.is_cell = !line.is_net;
        }
        return line;
    }

    // What a line with `what` has with one pin more
    std::uint32_t with_pin(std::uint32_t what, CellId id, const LinePin& pin) {
        const signal::CellTable& table = signals_.tables()[id];
        std::uint32_t kind = tally_.kind_at(id, pin.line, pin.pin);
        std::uint32_t next = 0;
        if (table.kinds[pin.line].does != Does::Cell) {
            const std::uint64_t key = std::uint64_t{what} << 32 | kind;
            if (!next_.find(key, next)) {
                next = number_of(what, kind, 1);
                next_.insert(key, next);
            }
            return next;
        }
        // (two cells of one subckt, with other values of its parameters, can have other pins)
        const Cell& cell = signals_.circuit().cells[id];
        const CellId below = cell.calls[pin.line - table.devices].cell;
        return number_of(what, kind, tally_.of(below, pin.pin).pins);
    }

    std::uint32_t number_of(std::uint32_t before, std::uint32_t kind, Count pins) {
        const What made{before, kind, add_counts(whats_[before].pins, pins)};
        const auto [known, is_new] =
            numbers_.try_emplace(std::make_tuple(made.before, made.kind, made.pins),
                                 static_cast<std::uint32_t>(whats_.size()));
        if (is_new) whats_.push_back(made);
        return known->second;
    }

    void add_rows(Place at, const std::vector<Line>& lines, bool devices_only) {
        const CellId id = q_.flat().cell_id(at);
        std::vector<PatternRow> names;
        std::map<std::uint32_t, size_t> count_of; // by what the lines have
        for (const Line& line : lines) {
            if (line.is_net || (devices_only && line.is_cell)) continue;
            names.push_back(PatternRow{{signals_.line_name(id, line.line)}, line.what});
            ++count_of[line.what];
        }
        std::map<std::uint32_t, std::vector<Pattern>> patterns;
        for (Pattern& pattern : patterns_of(names)) {
            patterns[static_cast<std::uint32_t>(names[pattern.first].kind)].push_back(
                std::move(pattern));
        }
        string path = q_.path_of(at);
        if (!path.empty()) path += ".";
        for (auto& [what, alike] : patterns) {
            size_t letters = 0;
            for (const Pattern& pattern : alike) {
                letters += pattern.texts.front().size() + pattern.range.size();
            }
            if (letters > kMostLetters && count_of[what] > 1) {
                // (the lines of a flat netlist, or the cells of a synthesis)
                alike.resize(1);
                alike[0] = Pattern{names[alike[0].first].texts, "", count_of[what], 0};
            }
            for (Pattern& pattern : alike) rows_.push_back(part_of(what, path, pattern));
        }
        for (const Line& line : lines) {
            if (line.is_net) rows_.push_back(part_of_net(path, id, line));
        }
    }

    NetPart part_of(std::uint32_t what, const string& path, Pattern& pattern) const {
        NetPart part;
        part.name = path + pattern.texts.front();
        part.kind = tally_.kind(whats_[what].kind).kind;
        part.model = tally_.kind(whats_[what].kind).model;
        part.pin = pins_of(what);
        part.pins = whats_[what].pins;
        part.range = std::move(pattern.range);
        part.count = pattern.count;
        return part;
    }

    // The names of the pins are those of the extraction, and there is one for each piece.
    NetPart part_of_net(const string& path, CellId id, const Line& line) const {
        NetPart part;
        part.name = path + signals_.line_name(id, line.line);
        part.model = signals_.model_of(id, line.line);
        part.pins = whats_[line.what].pins;
        return part;
    }

    string pins_of(std::uint32_t what) const {
        std::vector<string> names;
        for (; what != 0; what = whats_[what].before) {
            names.push_back(tally_.kind(whats_[what].kind).pin);
        }
        std::reverse(names.begin(), names.end());
        string text;
        for (const string& name : name_patterns(names)) text += (text.empty() ? "" : ", ") + name;
        return text;
    }

    SignalQuestion& q_;
    Signals& signals_;
    NetTally& tally_;
    std::vector<What> whats_ = {What{}}; // the first one: no pin
    std::map<std::tuple<std::uint32_t, std::uint32_t, Count>, std::uint32_t> numbers_;
    // The number with one pin of a device more, by the number and the kind of the pin
    FlatMap next_;
    std::vector<NetPart> rows_;
};

// The pins by kind in all the levels
class Totals {
  public:
    Totals(SignalQuestion& question, NetTally& tally) : q_(question), tally_(tally) {}

    void add(const std::vector<NetTally::Entry>& entries, Place at, NodeId node) {
        for (const NetTally::Entry& entry : entries) {
            std::uint32_t place = 0;
            if (place_of_.find(entry.kind, place)) {
                totals_[place].count = add_counts(totals_[place].count, entry.count);
                continue;
            }
            place_of_.insert(entry.kind, static_cast<std::uint32_t>(totals_.size()));
            totals_.push_back(Total{entry.kind, entry.count, at, node});
        }
    }

    // The most pins first
    std::vector<NetPins> rows() {
        std::stable_sort(totals_.begin(), totals_.end(),
                         [](const Total& a, const Total& b) { return a.count > b.count; });
        std::vector<NetPins> rows;
        for (const Total& total : totals_) {
            const PinKind& kind = tally_.kind(total.kind);
            NetPins row;
            row.kind = kind.kind;
            row.model = kind.model;
            row.pin = kind.pin;
            row.count = total.count;
            row.drives = kind.drives;
            row.first = q_.line_path(tally_.first(q_.flat(), total.at, total.node, total.kind));
            rows.push_back(std::move(row));
        }
        return rows;
    }

  private:
    struct Total {
        std::uint32_t kind = 0;
        Count count = 0;
        Place at = 0; // where the first one is
        NodeId node = 0;
    };

    SignalQuestion& q_;
    NetTally& tally_;
    std::vector<Total> totals_;
    FlatMap place_of_; // by kind
};

// The pins on the net in an instance and in those below it
Count pins_in(SignalQuestion& q, NetTally& tally, Net net, Place at) {
    Count pins = 0;
    for (const Level& level : q.levels_in(net, at)) {
        for (const NodeId node : level.nodes) {
            pins = add_counts(pins, tally.of(q.flat().cell_id(level.at), node).pins);
        }
    }
    return pins;
}

// The same of an instance, as the level above counts them: a subckt that is one device has the pins
// of one there
Count pins_from_above(SignalQuestion& q, NetTally& tally, Net net, Place at) {
    const signal::CellTables& tables = q.signals().tables();
    signal::Flat& flat = q.flat();
    const Place above = flat.above(at);
    const CellId id = flat.cell_id(above);
    const std::uint32_t own = tables[id].devices + flat.call(at);
    if (tables[id].kinds[own].does == Does::Cell || q.is_in(flat.home(net), at)) {
        return pins_in(q, tally, net, at);
    }
    Count pins = 0;
    for (const NodeId node : q.nodes_in(above, net)) {
        tables.for_each_pin(id, node, [&](std::uint32_t line, std::uint32_t) {
            if (line == own) ++pins;
        });
    }
    return pins;
}

// Those that are in no instance below `scope`, and not in it: what each level above has beside it
Count pins_outside(SignalQuestion& q, NetTally& tally, Net net, Place scope) {
    Count pins = 0;
    for (Place at = scope; at != 0; at = q.flat().above(at)) {
        const Count all = pins_in(q, tally, net, q.flat().above(at));
        if (all == kCountOverflow) return all;
        pins = add_counts(pins, all - pins_from_above(q, tally, net, at));
    }
    return pins;
}

bool net_summary(Signals& signals, string_view scope_path, string_view name, const Page& page,
                 NetSummary& answer, QueryError& error) {
    SignalQuestion q(signals);
    Place scope = 0;
    Net net = 0;
    std::vector<string> notes;
    if (!q.find_instance(scope_path, scope, error) ||
        !q.find_net(scope_path, scope, name, net, notes, error)) {
        return false;
    }
    answer = NetSummary{};
    answer.net = q.name_of(net);
    const char supply = q.flat().supply(net);
    if (supply != 0) answer.supply = supply == 'p' ? "power" : "ground";
    answer.names = name_patterns(q.other_names(net));

    NetTally tally(signals);
    Totals devices(q, tally), cells(q, tally);
    const std::vector<Level> levels = q.levels_in(net, scope);
    for (const Level& level : levels) {
        for (const NodeId node : level.nodes) {
            const NetTally::Tally& own = tally.of(q.flat().cell_id(level.at), node);
            devices.add(own.devices, level.at, node);
            cells.add(own.cells, level.at, node);
            answer.pins = add_counts(answer.pins, own.pins);
            answer.wires = add_counts(answer.wires, own.wires);
        }
    }
    answer.devices = devices.rows();
    answer.cells = cells.rows();
    answer.has_outside = scope != 0;
    if (answer.has_outside) answer.outside = pins_outside(q, tally, net, scope);
    Parts parts(q, tally);
    answer.level = q.path_of(parts.add(levels.front(), net));
    for (size_t k = 1; k < levels.size(); ++k) parts.add_as_is(levels[k]);
    if (!page_of(parts.take(), page, answer.parts, error)) return false;
    answer.caveats = std::move(notes);
    if (answer.pins == kCountOverflow) {
        answer.caveats.push_back("overflow: there are more than 2^64 pins");
    }
    append(answer.caveats, signals.caveats());
    return true;
}

} // namespace

bool net_summary(const Session& session, string_view scope_path, string_view net, const Page& page,
                 NetSummary& answer, QueryError& error, bool as_written) {
    const auto summary = [&](Signals& signals) {
        return net_summary(signals, scope_path, net, page, answer, error);
    };
    return as_written ? session.with_nets(summary) : session.with_signals(summary);
}

} // namespace spice::query
