// The answer `devices`, read from the circuit (spice/circuit.h).
#include "query/devices.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

#include "elab/element_values.h"
#include "hier/instance.h"
#include "query/paths.h"
#include "query/show.h"
#include "spice/circuit.h"
#include "spice/count.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

// Of a name given twice the last value counts.
void set(DeviceRow& row, DeviceValue value) {
    for (DeviceValue& known : row.params) {
        if (known.name != value.name) continue;
        known = std::move(value);
        return;
    }
    row.params.push_back(std::move(value));
}

void set(DeviceRow& row, string_view name, double number) {
    // (`C1 a b infinity`: JSON has no such number)
    const bool is_infinity = std::isinf(number);
    set(row,
        DeviceValue{ascii_lower(name), !is_infinity, number, is_infinity ? "infinity" : "", {}});
}

// One more number of the list `name`
void add_to_list(DeviceRow& row, string_view name, double number) {
    for (DeviceValue& known : row.params) {
        if (known.list.empty() || !equals_ignore_case(known.name, name)) continue;
        known.list.push_back(number);
        return;
    }
    row.params.push_back(DeviceValue{ascii_lower(name), true, number, string(), {number}});
}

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
        return totals_[static_cast<std::size_t>(&cell - circuit_.cells.data())];
    }

    // Adds the rows of those in `at` and in the instances below it to `rows`, without the first
    // `skip`, up to `most` rows
    void add_rows(const Instance& at, Count& skip, std::size_t most,
                  std::vector<DeviceRow>& rows) const {
        for_each_list(*at.cell, [&](const auto& list) {
            std::size_t k = 0;
            if (kind_.empty()) { // each one is wanted
                k = static_cast<std::size_t>(std::min<Count>(skip, list.size()));
                skip -= k;
            }
            for (; k < list.size() && rows.size() < most; ++k) {
                if (!is_wanted(list[k])) continue;
                if (skip > 0) {
                    --skip;
                } else {
                    rows.push_back(row_of(at, list[k]));
                }
            }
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

    template <class T>
    DeviceRow row_of(const Instance& at, const T& d) const {
        DeviceRow row;
        row.path = ascii_lower(at.full_name(d.name()));
        row.kind = kind_name(d.line->kind(), d.name());
        for (NodeId node : d.nodes) {
            row.nodes.push_back(ascii_lower(circuit_.node_name(circuit_.node(at, node))));
        }
        if (d.model != kNoId) {
            const spice::ModelCard& model = circuit_.models[d.model];
            row.model = string(model.name);
            if (model.card != nullptr) {
                row.model_type = ascii_lower(model.card->text((*model.card)->type_text));
            }
        }
        row.m = at.m * d.m;
        add_values(at, d, row);
        for (const Param& p : d.params) {
            if (is_list_name(p.name)) {
                add_to_list(row, p.name, p.value);
            } else if (!is_multiplier(p.name)) {
                set(row, p.name, p.value);
            }
        }
        for (const Expression& e : d.expressions) {
            set(row, DeviceValue{ascii_lower(e.name), false, 0, e.text, {}});
        }
        return row;
    }

    // What a device of the type has more than its parameters
    void add_values(const Instance&, const Device&, DeviceRow&) const {}
    void add_values(const Instance&, const PassiveDevice& d, DeviceRow& row) const {
        if (d.has_value) set(row, d.name().substr(0, 1), d.value); // `r`, `c`, `l`
    }
    void add_values(const Instance&, const SourceDevice& d, DeviceRow& row) const {
        set(row, "dc", d.dc);
        if (d.has_ac) {
            set(row, "ac", d.ac_mag);
            set(row, "acphase", d.ac_phase);
        }
        row.function = ascii_lower(d.function);
        row.values = d.function_values;
    }
    void add_values(const Instance&, const MosfetDevice& d, DeviceRow& row) const {
        if (d.l > 0) set(row, "l", d.l); // (0: it cannot be computed)
        if (d.w > 0) set(row, "w", d.w);
        set(row, "nf", d.nf);
    }
    void add_values(const Instance& at, const ControlledSourceDevice& d, DeviceRow& row) const {
        row.form = form_name(d.form);
        row.values = d.values;
        row.denominator = d.denominator;
        for (std::uint32_t source : d.sources) {
            row.controls.push_back(
                source == kNoId
                    ? string()
                    : ascii_lower(at.full_name(at.cell->voltage_sources[source].name())));
        }
    }
    void add_values(const Instance& at, const MutualInductorDevice& d, DeviceRow& row) const {
        if (d.model == kNoId) set(row, "k", d.coupling);
        for (FlatInductor place : d.inductors) {
            row.controls.push_back(
                place == kNoInductor
                    ? string()
                    : ascii_lower(circuit_.inductor_name(at.first_inductor + place)));
        }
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

// The instance `path` of the circuit
bool find_instance(const Session& session, string_view path, Instance& at, QueryError& error) {
    at = session.circuit().root();
    if (trim(path).empty()) return true;
    return session.with_readers([&](Readers& readers) {
        FoundPath found;
        if (!find_path(session, readers, path, PathWant::Instance, found, error) ||
            !is_scope(found, path, error)) {
            return false;
        }
        for (std::size_t k = found.root_levels; k < found.steps.size(); ++k) {
            const std::vector<Call>& calls = at.cell->calls;
            const auto call = std::find_if(calls.begin(), calls.end(), [&](const Call& c) {
                return c.line == found.steps[k].line;
            });
            if (call == calls.end()) {
                return bad_argument(error, ticked(scope_name(found, k)) +
                                               " is not in the circuit (query `diagnostics`)");
            }
            at = session.circuit().child(at, *call);
        }
        return true;
    });
}

std::vector<string> caveats_of(const Session& session) {
    std::vector<string> caveats;
    if (session.root_kind() == RootKind::None) {
        caveats.push_back("the deck has definitions alone: load it with `top` set to a subckt name "
                          "to get the devices of that subckt");
    }
    const Circuit& circuit = session.circuit();
    if (circuit.errors + circuit.warnings > 0) {
        string counts;
        if (circuit.errors > 0) counts = counted(circuit.errors, "error", "errors");
        if (circuit.warnings > 0) {
            counts += (counts.empty() ? "" : " and ") +
                      counted(circuit.warnings, "warning", "warnings");
        }
        caveats.push_back("the circuit has " + counts +
                          " (query `diagnostics`): a value that cannot be computed is not in "
                          "`params`");
    }
    if (const std::size_t n = session.netlist().alters.size()) {
        caveats.push_back("the devices are those of the first run: the deck has " +
                          counted(n, "`.alter` block", "`.alter` blocks"));
    }
    const bool has_dspf = session.with_dspf([](dspf::DspfFiles& files) {
        return !files.included().empty() || !files.back_annotated().empty();
    });
    if (has_dspf) {
        caveats.push_back("the resistors and capacitors of the DSPF files are not in the list "
                          "(query `summary` counts them)");
    }
    return caveats;
}

} // namespace

bool devices(const Session& session, string_view path, string_view kind, const Page& page,
             Devices& answer, QueryError& error) {
    string wanted;
    Instance at;
    PageRange range;
    if (!read_kind(kind, wanted, error) || !find_instance(session, path, at, error)) return false;
    const DeviceList list(session.circuit(), std::move(wanted));
    const auto total = static_cast<std::size_t>(list.total(*at.cell));
    if (!page_range(total, page, range, error)) return false;
    answer = Devices{};
    answer.devices = paged<DeviceRow>(range, page);
    Count skip = range.first;
    if (range.first < range.last) {
        list.add_rows(at, skip, range.last - range.first, answer.devices.items);
    }
    answer.caveats = caveats_of(session);
    return true;
}

} // namespace spice::query
