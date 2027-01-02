// The answer `devices`, read from the circuit (spice/circuit.h).
#include "query/devices.h"

#include <algorithm>
#include <cstddef>
#include <utility>

#include "query/device_row.h"
#include "query/devices_on.h"
#include "query/paths.h"
#include "query/show.h"
#include "query/signals.h"
#include "spice/circuit.h"
#include "spice/count.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::size_t;
using std::string;
using std::string_view;

// The devices of one kind, or of every kind for an empty `kind`
class DeviceList {
  public:
    DeviceList(const Circuit& circuit, string kind) : circuit_(circuit), kind_(std::move(kind)) {
        // (a cell comes after the cells that it calls)
        for (const Cell& cell : circuit.cells) {
            Count n = 0;
            for_each_list(cell, [&](const auto& list) {
                n += kind_.empty() ? list.size()
                                   : static_cast<Count>(std::count_if(
                                         list.begin(), list.end(),
                                         [&](const Device& d) { return is_wanted(d); }));
            });
            for (const Call& call : cell.calls) n = add_counts(n, totals_[call.cell]);
            totals_.push_back(n);
        }
    }

    // The devices in an instance of `cell` and in those below it
    Count total(const Cell& cell) const {
        return totals_[static_cast<size_t>(&cell - circuit_.cells.data())];
    }

    // Adds the rows of those in `at` and in the instances below it to `rows`, without the first
    // `skip`, up to `most` rows
    void add_rows(const Instance& at, Count& skip, size_t most,
                  std::vector<DeviceRow>& rows) const {
        size_t first = 0; // the number of the first device of the list
        for_each_list(*at.cell, [&](const auto& list) {
            size_t k = 0;
            if (kind_.empty()) { // each one is wanted
                k = static_cast<size_t>(std::min<Count>(skip, list.size()));
                skip -= k;
            }
            for (; k < list.size() && rows.size() < most; ++k) {
                if (!is_wanted(list[k])) continue;
                if (skip > 0) {
                    --skip;
                } else {
                    rows.push_back(device_row(circuit_, at, first + k));
                }
            }
            first += list.size();
        });
        for (const Call& call : at.cell->calls) {
            if (rows.size() >= most) return;
            const Count below = totals_[call.cell];
            if (skip >= below) {
                skip -= below;
            } else {
                add_rows(circuit_.child(at, call), skip, most, rows);
            }
        }
    }

  private:
    bool is_wanted(const Device& d) const {
        return kind_.empty() || kind_name(d.line->kind(), d.name()) == kind_;
    }

    const Circuit& circuit_;
    const string kind_;
    std::vector<Count> totals_; // by CellId, `total`
};

// A kind of `kind_name`, in any letter case
bool read_kind(string_view text, string& kind, QueryError& error) {
    kind = ascii_lower(trim(text));
    if (kind.empty() || (kind.size() == 1 && is_ascii_letter(kind[0]))) return true;
    string all;
    for (RecordKind k : {RecordKind::Resistor, RecordKind::Capacitor, RecordKind::Inductor,
                         RecordKind::VoltageSource, RecordKind::CurrentSource, RecordKind::Port,
                         RecordKind::Mosfet, RecordKind::Bjt, RecordKind::Jfet, RecordKind::Diode,
                         RecordKind::SubcktCall}) {
        const string name = kind_name(k, '\0');
        if (name == kind) return true;
        all += ticked(name) + ", ";
    }
    return bad_argument(error, "kind " + ticked(kind) + " is not one of " + all +
                                   "nor the letter of another element (`e`, `k`)");
}

// What the list leaves out, and what is not sure in it
std::vector<string> caveats_of(const Session& session) {
    std::vector<string> caveats = value_caveats(session.circuit());
    const bool has_dspf = session.with_dspf([](dspf::DspfFiles& files) {
        return !files.included().empty() || !files.back_annotated().empty();
    });
    if (has_dspf) {
        caveats.push_back("the resistors and capacitors of the DSPF files are not in the list "
                          "(query `summary` counts them)");
    }
    return caveats;
}

// The caveats that the questions about signals have too, in other words (Signals::caveats)
std::vector<string> caveats_of_list(const Session& session) {
    std::vector<string> caveats;
    if (session.root_kind() == RootKind::None) {
        caveats.push_back("the deck has definitions alone: load it with `top` set to a subckt name "
                          "to get the devices of that subckt");
    }
    append(caveats, caveats_of(session));
    if (const size_t n = session.netlist().alters.size()) {
        caveats.push_back("the devices are those of the first run: the deck has " +
                          counted(n, "`.alter` block", "`.alter` blocks"));
    }
    return caveats;
}

// The devices in an instance and below it, or those of one kind
bool list_all(const Session& session, const Instance& at, const string& kind, const Page& page,
              Devices& answer, QueryError& error) {
    PageRange range;
    const DeviceList list(session.circuit(), kind);
    if (!page_range(static_cast<size_t>(list.total(*at.cell)), page, range, error)) return false;
    answer.devices = paged<DeviceRow>(range, page);
    Count skip = range.first;
    if (range.first < range.last) {
        list.add_rows(at, skip, range.last - range.first, answer.devices.items);
    }
    answer.caveats = caveats_of_list(session);
    return true;
}

// Where the `=` after the name of a pin is in `g=clk`; npos: the text is a net alone, as `n\=b`, whose
// name has this character
size_t end_of_pin(string_view text) {
    const size_t sign = text.find('=');
    if (sign == string_view::npos) return sign;
    const string_view pin = trim(text.substr(0, sign));
    return pin.empty() || pin.back() == '\\' ? string_view::npos : sign;
}

// Those of them that are on all of `nets`
bool list_on(Signals& signals, string_view path, const Instance& at, const string& kind,
             const std::vector<string>& nets, const Page& page, Devices& answer,
             QueryError& error) {
    SignalQuestion q(signals);
    signal::Place scope = 0;
    if (!q.find_instance(path, scope, error)) return false;
    std::vector<AskedPin> asked;
    bool has_pins = false;
    for (const string_view text : nets) {
        const size_t sign = end_of_pin(text);
        AskedPin made;
        if (sign != string_view::npos) made.pin = ascii_lower(trim(text.substr(0, sign)));
        const string_view name = sign == string_view::npos ? text : text.substr(sign + 1);
        std::vector<string> notes;
        if (!q.find_net(path, scope, name, made.net, notes, error)) {
            // (the net `n\=b`, which the answers write as `n=b`)
            QueryError other;
            notes.clear();
            if (made.pin.empty() || !q.find_net(path, scope, text, made.net, notes, other)) {
                return false;
            }
            made.pin.clear();
            error = QueryError{};
        }
        has_pins = has_pins || !made.pin.empty();
        append_new(answer.caveats, notes); // (`d=n1`, `g=n1`: once)
        answer.nets.push_back(q.name_of(made.net));
        asked.push_back(std::move(made));
    }
    DevicesOn list(q, scope, asked, kind);
    const Count total = list.total();
    PageRange range;
    if (!page_range(static_cast<size_t>(total), page, range, error)) return false;
    answer.devices = paged<DeviceRow>(range, page);
    if (range.first < range.last) {
        list.add_rows(at, range.first, range.last - range.first, answer.devices.items);
    }
    if (total == 0 && has_pins) {
        for (AskedPin& pin : asked) pin.pin.clear();
        if (const Count others = DevicesOn(q, scope, asked, kind).total()) {
            answer.caveats.push_back(counted(others, "device is", "devices are") + " on " +
                                     (nets.size() == 1 ? "the net" : "all the nets") +
                                     ", but not with the pins that were asked");
        }
    }
    append(answer.caveats, signals.caveats());
    append(answer.caveats, caveats_of(signals.session()));
    return true;
}

} // namespace

bool devices(const Session& session, string_view path, string_view kind,
             const std::vector<string>& nets, const Page& page, Devices& answer,
             QueryError& error) {
    string wanted;
    Way way;
    if (!read_kind(kind, wanted, error) || !find_way(session, path, way, error)) return false;
    Instance at = session.circuit().root();
    for (const Call* call : way) at = session.circuit().child(at, *call);
    answer = Devices{};
    if (nets.empty()) return list_all(session, at, wanted, page, answer, error);
    return session.with_signals([&](Signals& signals) {
        return list_on(signals, path, at, wanted, nets, page, answer, error);
    });
}

} // namespace spice::query
