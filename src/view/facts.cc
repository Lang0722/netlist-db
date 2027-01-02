// What a block is made of, and what the netlist simulates.
#include <algorithm>
#include <map>

#include "query/analyses.h"
#include "query/subckts.h"
#include "spice/netlist.h"
#include "view/navigator.h"
#include "view/parameters.h"
#include "view/results.h"

namespace spice::view {

using namespace query;
using std::size_t;
using std::string;
using std::string_view;

// The cells in a level and below it, level by level, each one once: with the first instance, and
// how many there are in one instance of the level. Those that stand for a device of the PDK are
// only among them when all are wanted.
std::vector<Navigator::Below> Navigator::below(const std::vector<Below>& starts,
                                               bool are_all) const {
    std::vector<Below> all;
    std::vector<bool> is_there(circuit_.cells.size());
    const auto is_wanted = [&](const Call& call) {
        return are_all || devices_.kind_of(call).empty();
    };
    for (const Below& start : starts) {
        if (!is_there[start.cell]) all.push_back({start.cell, start.path, 0});
        is_there[start.cell] = true;
    }
    for (size_t k = 0; k < all.size(); ++k) {
        const string above = all[k].path.empty() ? "" : all[k].path + ".";
        for (const Call& call : circuit_.cells[all[k].cell].calls) {
            if (is_there[call.cell] || !is_wanted(call)) continue;
            is_there[call.cell] = true;
            all.push_back({call.cell, above + string(call.name()), 0, &call, k});
        }
    }
    // A cell comes after those that it calls: so the callers first
    std::vector<Count> copies(circuit_.cells.size());
    for (const Below& start : starts) copies[start.cell] = 1;
    for (size_t k = circuit_.cells.size(); k-- > 0;) {
        if (copies[k] == 0) continue;
        for (const Call& call : circuit_.cells[k].calls) {
            if (is_wanted(call)) copies[call.cell] = add_counts(copies[call.cell], copies[k]);
        }
    }
    for (Below& one : all) one.copies = copies[one.cell];
    return all;
}

bool Navigator::starts_at(string_view path, std::vector<Below>& starts) {
    if (path.empty() && session_.root_kind() == RootKind::None) {
        for (CellId k : tops_) starts.push_back({k, name_of(circuit_.cells[k]), 1});
        return true;
    }
    Place at;
    if (!find_place(path, at)) return false;
    starts.push_back({id_of(*at.cell), at.path, 1});
    return true;
}

string Navigator::devices(string_view path, size_t most, size_t from) {
    std::vector<Below> starts;
    if (!starts_at(path, starts)) return error_text("no instance has this path");
    size_t total = 0;
    JsonWriter out;
    out.begin_object();
    out.key("cells");
    out.begin_array();
    for (const Below& one : below(starts)) {
        const Cell& cell = circuit_.cells[one.cell];
        size_t number = total; // of a device
        devices_.for_each_part(cell, [&](const ElementLine&, const std::vector<NodeId>&,
                                         string_view kind) { total += !is_block(kind); });
        if (total == number || total <= from || number >= from + most) continue;
        out.begin_object();
        out.string("path", one.path);
        out.string("cell", name_of(cell));
        out.number("copies", one.copies);
        if (cell.def != nullptr) {
            write_place(out, cell.def->file, cell.def->def->name.line);
        } else {
            out.string("file", usual_path(session_.deck().files.front()->path));
        }
        Place at;
        find_place(one.path, at);
        Parameters parameters(session_, circuit_, at);
        out.key("devices");
        out.begin_array();
        write_elements(out, cell, parameters,
                       results_ != nullptr ? results_->number_of(at) : Results::kNone, false,
                       [&](const ElementLine&, string_view kind) {
                           if (is_block(kind)) return false;
                           ++number;
                           return number > from && number <= from + most;
                       });
        out.end_array();
        out.end_object();
    }
    out.end_array();
    out.number("total", total);
    out.end_object();
    return out.take();
}

// How many devices of each model are in a level and below it, and how many blocks of each cell
string Navigator::content(string_view path) {
    std::vector<Below> starts;
    if (!starts_at(path, starts)) return error_text("no instance has this path");
    struct Kind {
        string name;
        Count count = 0;
    };
    std::map<std::pair<string_view, string>, Kind> all; // by the kind and the name in small letters
    // (a flat netlist has millions of devices, and few models)
    std::map<ModelId, std::pair<string_view, Count>> models;
    auto add = [&](string_view kind, string_view name, Count n) {
        Kind& one = all[{kind, ascii_lower(name)}];
        if (one.name.empty()) one.name = name;
        one.count = add_counts(one.count, n);
    };
    const std::vector<Below> cells = below(starts);
    for (const Below& one : cells) {
        const Cell& cell = circuit_.cells[one.cell];
        for_each_list(cell, [&](const auto& list) {
            for (const auto& d : list) {
                if (d.model == kNoId) {
                    add(devices_.kind_of(d), "", one.copies);
                    continue;
                }
                auto& [kind, n] = models[d.model];
                if (kind.empty()) kind = devices_.kind_of(d);
                n = add_counts(n, one.copies);
            }
        });
        for (const Call& call : cell.calls) {
            if (const string_view kind = devices_.kind_of(call); !kind.empty()) {
                add(kind, name_of(circuit_.cells[call.cell]), one.copies);
            }
        }
    }
    for (const auto& [model, one] : models) {
        add(one.first, without_bin(circuit_.models[model].name), one.second);
    }
    JsonWriter out;
    out.begin_object();
    out.key("rows");
    out.begin_array();
    for (const auto& [key, one] : all) {
        out.begin_object();
        out.string("kind", key.first);
        out.string("model", one.name);
        out.number("count", one.count);
        out.end_object();
    }
    out.end_array();
    out.number("cells", cells.size() - starts.size());
    out.end_object();
    return out.take();
}

std::vector<string> Navigator::parameter_names(string_view path) {
    Place at;
    if (!find_place(path, at)) return {};
    return Parameters(session_, circuit_, at).names(session_.deck().files.front().get());
}

// What the netlist simulates, and how: its analyses, temperatures, measures, parameters and
// options, and the sections of the libraries that it asks for (the corners of the process)
string Navigator::simulation() const {
    static constexpr size_t kMost = 200; // of each list
    Page page;
    page.limit = kMost;
    Analyses answer;
    QueryError error;
    JsonWriter out;
    if (!query::analyses(session_, page, answer, error)) return error_text(error.message);
    auto place = [&](const Loc& loc) {
        out.string("file", usual_path(loc.file));
        out.number("line", loc.line);
    };
    auto rows = [&](const char* name, const auto& list, auto text_of_row) {
        out.key(name);
        out.begin_array();
        for (const auto& row : list) {
            out.begin_object();
            out.string("text", text_of_row(row));
            place(row.loc);
            out.end_object();
        }
        out.end_array();
    };
    out.begin_object();
    out.key("temperatures");
    out.begin_array();
    for (double t : answer.temperatures) out.real(t);
    out.end_array();
    rows("analyses", answer.analyses.items, [](const AnalysisRow& row) { return row.text; });
    rows("measures", answer.measures.items, [](const MeasureRow& row) { return row.text; });

    const Deck& deck = session_.deck();
    out.key("libraries");
    out.begin_array();
    for (const auto& file : deck.files) {
        if (!file->section.empty()) continue; // (a section asks for others)
        for (const Include& line : file->root.includes) {
            const IncludeResult& read = deck.includes[line.request];
            const SourceFile* library = read.ok() ? deck.files[read.file].get() : nullptr;
            const string& name = library != nullptr ? library->section : read.section;
            if (name.empty()) continue; // `.include`
            out.begin_object();
            out.string("section", name);
            out.string("library", usual_path(library != nullptr ? library->path : read.path));
            place({file->path, line.pos.line});
            out.end_object();
        }
    }
    out.end_array();

    const Level& top = session_.netlist().top;
    out.key("options");
    out.begin_array();
    for (size_t k = 0; k < std::min(kMost, top.options.size()); ++k) {
        const Item<Option>& option = top.options[k];
        out.begin_object();
        out.string("name", option.text(option->name));
        if (option->value.is_set()) {
            out.string("text", one_line(option.text(option->value.text()), false));
        }
        place(session_.loc(option.file, option->name.line));
        out.end_object();
    }
    out.end_array();

    out.key("params"); // of the top level, as they are written
    out.begin_array();
    size_t n = 0;
    for (const Item<KeyValue>& p : top.params) {
        if (p.file != deck.files.front().get() || n++ >= kMost) {
            continue; // (a model file has thousands)
        }
        out.begin_object();
        out.string("name", p.text(p->key));
        out.string("text", one_line(p.text(p->value.text()), false));
        const Loc loc = session_.loc(p.file, p->key.line);
        place(loc);
        out.end_object();
    }
    out.end_array();
    out.end_object();
    return out.take();
}

} // namespace spice::view
