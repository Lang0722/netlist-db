// The answers about definitions: list_subckts, subckt_info, subckt_text.
#include "query/subckts.h"

#include <algorithm>
#include <set>
#include <unordered_map>
#include <unordered_set>

#include "dspf/format/lines.h"
#include "elab/rcl_line.h"
#include "hier/roots.h"
#include "query/duplicates.h"
#include "query/show.h"
#include "query/suggest.h"
#include "query/written.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

// `file:line`
string loc_text(const Session& session, const SourceFile* file, std::uint32_t line) {
    const Loc loc = session.loc(file, line);
    return loc.file + ":" + std::to_string(loc.line);
}

Loc def_loc(const Session& session, const SubcktDef& def) {
    return session.loc(def.file, def.def->name.line);
}

// The X lines that bind to each definition: on the paths from the root, or
// where an unreached definition is written. A line counts once for each
// definition it binds to.
std::unordered_map<const SubcktDef*, std::size_t> bound_x_lines(const HierFacts& facts) {
    std::unordered_map<const SubcktDef*, std::size_t> counts;
    std::vector<const SubcktDef*> seen;
    for (const HierFacts::XLine& x : facts.x_lines) {
        seen.clear();
        for (const HierFacts::Binding& binding : x.bindings) {
            if (binding.def == nullptr ||
                std::find(seen.begin(), seen.end(), binding.def) != seen.end()) {
                continue;
            }
            seen.push_back(binding.def);
            ++counts[binding.def];
        }
    }
    return counts;
}

// The model cards a line of `def` sees: those of its level, of the levels it
// is written inside, and of the top level
bool is_visible_card(const Netlist& netlist, const SubcktDef* def, string_view name) {
    auto in_level = [&](const Level& level) {
        for (const Item<Model>& model : level.models) {
            if (equals_ignore_case(model.text(model->name), name)) return true;
        }
        return false;
    };
    for (const SubcktDef* at = def; at != nullptr; at = at->parent) {
        if (in_level(at->body)) return true;
    }
    return in_level(netlist.top);
}

// The model of an element as HSPICE reads the line: an R, C or L word is a
// model only when a card of that name is visible (golden `res_model`).
string_view model_of(const Netlist& netlist, const SubcktDef* def, const ElementLine& line) {
    switch (line.kind()) {
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor:
        if (!line.passive().model.is_set()) return {};
        return read_rcl_line(line,
                             [&](string_view name) { return is_visible_card(netlist, def, name); })
            .model;
    case RecordKind::Mosfet: return line.text(line.mosfet().model);
    case RecordKind::Bjt: return line.text(line.bjt().model);
    case RecordKind::Diode: return line.text(line.diode().model);
    default: return {};
    }
}

// The element lines of `def` as written that are not X lines
std::size_t device_count(const SubcktDef& def) {
    std::size_t devices = 0;
    auto count = [&](const ElementLine& line, bool) {
        if (line.kind() != RecordKind::SubcktCall) ++devices;
    };
    for_each_written(def.body, &Level::elements, &BlockPlace::elements, count);
    return devices;
}

SubcktRow subckt_row(const Session& session, const SubcktDef& def,
                     const std::unordered_map<const SubcktDef*, std::size_t>& x_lines) {
    SubcktRow row;
    row.name = qualified_name(def);
    row.ports = def.def->ports.size();
    row.devices = device_count(def);
    row.has_x_lines = true;
    auto bound = x_lines.find(&def);
    row.x_lines = bound == x_lines.end() ? 0 : bound->second;
    CopiesShown copies = copies_of(session, def);
    row.has_copies = copies.has_count;
    row.copies = copies.count;
    row.copies_note = std::move(copies.note);
    row.loc = def_loc(session, def);
    return row;
}

struct ListedDef {
    string key;            // the qualified name in lower case
    std::size_t order = 0; // in `all_definitions`
    const SubcktDef* def = nullptr;
    // The keys of the sorts by copies and by devices
    bool has_copies = false;
    std::uint64_t copies = 0;
    std::size_t devices = 0;

    bool operator<(const ListedDef& other) const {
        return key != other.key ? key < other.key : order < other.order;
    }
};

// Ties are in name order.
bool listed_before(SubcktSort sort, const ListedDef& a, const ListedDef& b) {
    switch (sort) {
    case SubcktSort::Name: break;
    case SubcktSort::Copies:
        // Definitions with no number last
        if (a.has_copies != b.has_copies) return a.has_copies;
        if (a.copies != b.copies) return a.copies > b.copies;
        break;
    case SubcktSort::Devices:
        if (a.devices != b.devices) return a.devices > b.devices;
        break;
    }
    return a < b;
}

NameText name_text(const SourceFile& file, const KeyValue& item) {
    NameText shown;
    shown.name = string(text_of(file.text, item.key));
    if (item.value.is_set())
        shown.text = one_line(text_of(file.text, item.value.text()), item.value.quoted());
    return shown;
}

// The definitions of `def`'s name in the later runs, at its level
std::vector<string> alter_caveats(const Session& session, const SubcktDef& def) {
    std::vector<string> caveats;
    if (def.parent != nullptr) return caveats;
    const std::vector<Level>& alters = session.netlist().alters;
    for (std::size_t k = 0; k < alters.size(); ++k) {
        const SubcktDef* again = alters[k].find_subckt(def.name());
        if (again == nullptr) continue;
        caveats.push_back("subckt " + ticked(def.name()) + " is defined again by .alter #" +
                          std::to_string(k + 1) + " at " +
                          loc_text(session, again->file, again->def->name.line) +
                          ": this answer describes the first run");
    }
    return caveats;
}

string replaced_caveat(const Session& session, const SubcktDef& def) {
    const WrittenAt& first = def.replaced.front();
    return "HSPICE rejects this deck: " + ticked(qualified_name(def)) + " is also defined at " +
           loc_text(session, first.file, first.pos.line) +
           " (golden `dup_subckt`). Queries use this definition, the last one";
}

// The children of `def`: its X lines as written, by the subckt name they
// call, in the order of the first line
std::vector<ChildCall> children(const Session& session, const SubcktDef& def) {
    const HierFacts& facts = session.facts();
    std::vector<ChildCall> calls;
    std::vector<string> keys;                         // per call
    std::vector<std::vector<const SubcktDef*>> bound; // per call
    for (const ElementLine* line : written_elements(def.body)) {
        if (line->kind() != RecordKind::SubcktCall) continue;
        const string_view callee = line->text(line->subckt_call().subckt);
        const string key = subckt_key(callee);
        std::size_t c = 0;
        while (c < keys.size() && keys[c] != key) ++c;
        if (c == keys.size()) {
            keys.push_back(key);
            bound.emplace_back();
            calls.emplace_back();
            calls[c].subckt = string(callee);
            calls[c].analysed = true;
        }
        ++calls[c].x_lines;
        const HierFacts::XLine* x = facts.x_line(line);
        if (x == nullptr) continue; // in a branch that no walk takes
        for (const HierFacts::Binding& binding : x->bindings) {
            if (binding.def == nullptr) {
                calls[c].unresolved = true;
            } else if (std::find(bound[c].begin(), bound[c].end(), binding.def) == bound[c].end()) {
                bound[c].push_back(binding.def);
            }
        }
    }
    for (std::size_t c = 0; c < calls.size(); ++c) {
        std::sort(bound[c].begin(), bound[c].end(), [&](const SubcktDef* a, const SubcktDef* b) {
            return facts.definition_index.at(a) < facts.definition_index.at(b);
        });
        for (const SubcktDef* target : bound[c])
            calls[c].binds_to.push_back(qualified_name(*target));
    }
    return calls;
}

std::vector<DeviceGroup> devices_by_type(const Session& session, const SubcktDef& def) {
    std::vector<DeviceGroup> groups;
    for (const ElementLine* line : written_elements(def.body)) {
        if (line->kind() == RecordKind::SubcktCall) continue;
        const string type = kind_name(line->kind(), line->name());
        std::size_t g = 0;
        while (g < groups.size() && groups[g].type != type) ++g;
        if (g == groups.size()) {
            groups.emplace_back();
            groups[g].type = type;
        }
        ++groups[g].count;
        const string_view model = model_of(session.netlist(), &def, *line);
        std::vector<string>& models = groups[g].models;
        const bool is_new =
            !model.empty() && std::none_of(models.begin(), models.end(), [&](const string& m) {
                return equals_ignore_case(m, model);
            });
        if (is_new) models.emplace_back(model);
    }
    std::sort(groups.begin(), groups.end(), [](const DeviceGroup& a, const DeviceGroup& b) {
        return a.count != b.count ? a.count > b.count : a.type < b.type;
    });
    return groups;
}

// For each `.option sim_dspf` file whose names reach instances of `def`
// below its scope
std::vector<string> below_scope_caveats(const Session& session, const SubcktDef& def) {
    std::vector<string> caveats;
    session.with_dspf([&](dspf::DspfFiles& files) {
        for (const dspf::BackAnnotated& ba : files.back_annotated()) {
            std::vector<string> reached;
            std::vector<std::uint32_t> indexes;
            for (std::size_t k = 0; k < ba.below.size(); ++k) {
                if (ba.below[k].def != &def) continue;
                reached.push_back(ticked(ba.below[k].path));
                indexes.push_back(static_cast<std::uint32_t>(k));
            }
            if (reached.empty()) continue;
            std::size_t blocks = 0;
            for (const dspf::BlockFit& fit : ba.fits) {
                const bool of_reached =
                    fit.kind == dspf::BlockFit::Kind::Below &&
                    std::find(indexes.begin(), indexes.end(), fit.instance) != indexes.end();
                if (of_reached) ++blocks;
            }
            string shown;
            for (std::size_t k = 0; k < reached.size() && k < 5; ++k) {
                shown += (k == 0 ? "" : ", ") + reached[k];
            }
            if (reached.size() > 5) shown += ", ...";
            const dspf::Target& target = ba.target;
            const string scope =
                target.kind == dspf::Target::Kind::Def
                    ? "every instance of " + ticked(def_name(target.def))
                    : (target.path.empty() ? "the top level"
                                           : "the instance " + ticked(target.path));
            const std::size_t n = reached.size();
            const string name = ticked(qualified_name(def));
            caveats.push_back(
                "`.option sim_dspf` file " + ticked(ba.option.file) + " names " +
                counted(n, "instance", "instances") + " of " + name + " below " + scope + " (" +
                shown + "), and " + counted(blocks, "`*|NET` block", "`*|NET` blocks") + " of " +
                plural(n, "its", "their") + " own nets: `net_info` gives parasitics to " +
                plural(n, "that instance", "those instances") +
                " only (a port net that is joined to a net above gets the block of that net), "
                "and an instance of " +
                name +
                " elsewhere has none (not probed in HSPICE); `parasitics` counts the included "
                "DSPF files only");
        }
        return 0;
    });
    return caveats;
}

bool find_subckt(const Session& session, string_view name, const SubcktDef*& def,
                 QueryError& error) {
    FoundDefinition found = find_definition(session.netlist(), name);
    if (!subckt_found(found, name, error)) return false;
    def = found.def;
    return true;
}

bool is_include_line(string_view line) {
    line = trim_start(line);
    return starts_with_ignore_case(line, ".inc") || starts_with_ignore_case(line, ".lib");
}

// Without its line end; `at` moves to the next line. False at the end.
bool next_line(string_view text, std::size_t& at, string_view& line) {
    if (at > text.size()) return false;
    std::size_t end = text.find('\n', at);
    if (end == string_view::npos) end = text.size();
    line = text.substr(at, end - at);
    at = end + 1;
    return true;
}

bool text_lines(string_view text, const Page& page, PageRange& range, Paged<string>& lines,
                QueryError& error) {
    const auto total = static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n')) + 1;
    if (!page_range(total, page, range, error)) return false;
    lines = paged<string>(range, page);
    std::size_t at = 0;
    string_view line;
    for (std::size_t k = 0; k < range.last && next_line(text, at, line); ++k) {
        if (k < range.first) continue;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        lines.items.emplace_back(line);
    }
    return true;
}

// The lines `first` to `last` of an included DSPF, read again from the disk
bool dspf_lines(const Session& session, const SourceFile& file, std::uint32_t first,
                std::uint32_t last, std::vector<string>& lines, QueryError& error) {
    return session.with_dspf([&](dspf::DspfFiles& files) {
        for (const dspf::IncludedFile& included : files.included_files()) {
            if (included.file != &file) continue;
            dspf::LineStart start;
            for (const dspf::IncludedBlock& block : included.read.blocks) {
                if (block.net.at.line <= first && block.net.at.line >= start.line) {
                    start = block.net.at;
                }
            }
            const string shown = ticked(file.path);
            dspf::Lines read;
            dspf::ReadError why;
            dspf::Line line;
            if (included.read.source.lines_at(start, dspf::Ahead::No, read, why)) {
                while (read.next(line) && line.number <= last) {
                    if (line.number >= first) lines.emplace_back(line.body);
                }
                if (read.error().empty()) return true;
                why.message = read.error();
            }
            if (why.changed) {
                return query_failed(error, QueryError::Kind::SourceChanged,
                                    "the DSPF " + shown +
                                        " changed since the load (its size or its modification "
                                        "time): its lines cannot be read again. Load the deck "
                                        "again");
            }
            return query_failed(error, QueryError::Kind::SourceUnreadable,
                                "the DSPF " + shown + " cannot be read again (" + why.message +
                                    "): its lines are not given");
        }
        return true;
    });
}

} // namespace

string one_line(string_view text, bool quoted) {
    if (text.find_first_of("\n$") == string_view::npos) return string(text);
    string out;
    bool inside = quoted; // in quotes
    for (bool first = true; !text.empty(); first = false) {
        std::size_t end = text.find('\n');
        string_view line = text.substr(0, end);
        text = end == string_view::npos ? string_view() : text.substr(end + 1);
        line = trim_end(trim_start(line));
        if (!first) {
            if (starts_with(line, '*')) continue;
            if (starts_with(line, '+')) line = trim_start(line.substr(1));
        }
        std::size_t cut = line.size();
        for (std::size_t k = 0; k < line.size(); ++k) {
            if (line[k] == '\'') inside = !inside;
            if (line[k] == '$' && !inside) {
                cut = k;
                break;
            }
        }
        line = trim_end(line.substr(0, cut));
        if (line.empty()) continue;
        if (!out.empty()) out += ' ';
        out += line;
    }
    return out;
}

CopiesShown copies_of(const Session& session, const SubcktDef& def) {
    CopiesShown shown;
    if (session.root_kind() == RootKind::None) {
        shown.note = "no top-level instances";
        return shown;
    }
    const HierFacts::Definition* facts = session.facts().definition(&def);
    if (facts == nullptr) return shown;
    if (!facts->copies_known) {
        bool cycle = false;
        bool deep = false;
        for (const HierFacts::Problem& p : session.facts().problems) {
            if (p.count == 0) continue;
            cycle = cycle || p.error.kind == SelectError::Kind::Recursive;
            deep = deep || p.error.kind == SelectError::Kind::TooDeep;
        }
        const string cycle_text = "an `X` line inside an instance of the definition it calls (a "
                                  "cycle: HSPICE rejects the deck, diagnostic `subckt_cycle`)";
        const string deep_text = "an `X` line below " + std::to_string(kMaxHierarchyDepth) +
                                 " levels of instances (diagnostic `hierarchy_too_deep`)";
        shown.note = "not known: the walk does not go below " +
                     (cycle && deep ? cycle_text + " or " + deep_text
                      : deep        ? deep_text
                                    : cycle_text) +
                     " on an instance path through this definition";
        return shown;
    }
    if (facts->copies == kCountOverflow) {
        shown.note = "overflow";
        return shown;
    }
    shown.has_count = true;
    shown.count = facts->copies;
    if (!def.replaced.empty()) shown.note = replaced_caveat(session, def);
    return shown;
}

bool list_subckts(const Session& session, string_view filter, SubcktSort sort, const Page& page,
                  Paged<SubcktRow>& answer, QueryError& error) {
    filter = trim_end(trim_start(filter));
    const bool glob = filter.find_first_of("*?") != string_view::npos;
    const string lower_filter = ascii_lower(filter);
    const auto x_lines = bound_x_lines(session.facts());
    std::vector<ListedDef> listed;
    const std::vector<const SubcktDef*> defs = all_definitions(session.netlist());
    for (std::size_t k = 0; k < defs.size(); ++k) {
        string key = ascii_lower(qualified_name(*defs[k]));
        const bool kept = glob ? glob_matches(filter, key) : key.find(lower_filter) != string::npos;
        if (!kept) continue;
        ListedDef def;
        def.key = std::move(key);
        def.order = k;
        def.def = defs[k];
        // Only the counts are needed to sort
        if (sort == SubcktSort::Copies) {
            const CopiesShown copies = copies_of(session, *defs[k]);
            def.has_copies = copies.has_count;
            def.copies = copies.count;
        } else if (sort == SubcktSort::Devices) {
            def.devices = device_count(*defs[k]);
        }
        listed.push_back(std::move(def));
    }
    std::sort(listed.begin(), listed.end(),
              [&](const ListedDef& a, const ListedDef& b) { return listed_before(sort, a, b); });
    PageRange range;
    if (!page_range(listed.size(), page, range, error)) return false;
    answer = paged<SubcktRow>(range, page);
    for (std::size_t k = range.first; k < range.last; ++k) {
        answer.items.push_back(subckt_row(session, *listed[k].def, x_lines));
    }
    return true;
}

bool subckt_info(const Session& session, string_view name, const Page& page, SubcktInfo& answer,
                 QueryError& error) {
    const SubcktDef* found = nullptr;
    if (!find_subckt(session, name, found, error)) return false;
    const SubcktDef& def = *found;
    const Netlist& netlist = session.netlist();

    const std::vector<const ElementLine*> lines = written_elements(def.body);
    PageRange range;
    if (!page_range(lines.size(), page, range, error)) return false;
    answer.elements = paged<ElementBrief>(range, page);
    for (std::size_t at = range.first; at < range.last; ++at) {
        const ElementLine& line = *lines[at];
        ElementBrief brief;
        brief.name = string(line.name());
        brief.kind = kind_name(line.kind(), line.name());
        brief.model = string(model_of(netlist, &def, line));
        if (line.kind() == RecordKind::SubcktCall) {
            brief.callee = string(line.text(line.subckt_call().subckt));
        }
        brief.loc = session.loc(line.file, line.name_span().line);
        answer.elements.items.push_back(std::move(brief));
    }

    SubcktRow row = subckt_row(session, def, bound_x_lines(session.facts()));
    answer.name = std::move(row.name);
    answer.loc = row.loc;
    for (Span port : def.def->ports) answer.ports.emplace_back(text_of(def.file->text, port));
    for (const KeyValue& item : def.def->params)
        answer.defaults.push_back(name_text(*def.file, item));
    auto add_param = [&](const Item<KeyValue>& item, bool) {
        answer.params.push_back(name_text(*item.file, *item));
    };
    for_each_written(def.body, &Level::params, &BlockPlace::params, add_param);
    auto add_function = [&](const Item<ParamFunction>& f, bool) {
        string shown = string(f.text(f->name)) + "(";
        for (std::size_t k = 0; k < f->args.size(); ++k) {
            shown += (k == 0 ? "" : ",") + string(f.text(f->args[k]));
        }
        answer.funcs.push_back({shown + ")", one_line(f.text(f->body.text()), f->body.quoted())});
    };
    for_each_written(def.body, &Level::functions, &BlockPlace::functions, add_function);
    answer.devices_by_type = devices_by_type(session, def);
    answer.children = children(session, def);
    answer.has_x_lines = row.has_x_lines;
    answer.x_lines = row.x_lines;
    answer.has_copies = row.has_copies;
    answer.copies = row.copies;
    answer.copies_note = std::move(row.copies_note);

    if (!def.replaced.empty()) answer.caveats.push_back(replaced_caveat(session, def));
    for (string& caveat : alter_caveats(session, def)) answer.caveats.push_back(std::move(caveat));
    std::set<string> names; // in lower case
    for (const DuplicateName& dup : duplicate_names(def.body)) {
        names.insert(ascii_lower(dup.line->name()));
    }
    if (const std::size_t n = names.size()) {
        answer.caveats.push_back(counted(n, "element name", "element names") + " of " +
                                 ticked(qualified_name(def)) + " " + plural(n, "names", "name") +
                                 " more than one line (diagnostic `duplicate_element`): HSPICE "
                                 "rejects the deck when an instance path reaches it. Queries use "
                                 "the first line");
    }
    for (string& caveat : below_scope_caveats(session, def)) {
        answer.caveats.push_back(std::move(caveat));
    }
    session.with_dspf([&](dspf::DspfFiles& files) {
        std::vector<const dspf::IncludedDspf*> included = files.included_in(&def);
        answer.has_parasitics = !included.empty();
        if (answer.has_parasitics) {
            answer.parasitics.nets = included.front()->blocks();
            answer.parasitics.resistors = included.front()->resistors();
            answer.parasitics.capacitors = included.front()->capacitors();
        }
        return 0;
    });
    answer.connects = connect_statements(session, &def);
    return true;
}

std::vector<ConnectStatement> connect_statements(const Session& session, const SubcktDef* def) {
    std::vector<ConnectStatement> statements;
    std::uint32_t alter = 0;
    auto add = [&](const Item<Connect>& c, bool in_branch) {
        ConnectStatement statement;
        statement.node1 = string(c.text(c->node1));
        statement.node2 = string(c.text(c->node2));
        statement.loc = session.loc(c.file, c->node1.line);
        statement.alter = alter;
        statement.in_if = in_branch;
        statements.push_back(std::move(statement));
    };
    const Netlist& netlist = session.netlist();
    for_each_written(def == nullptr ? netlist.top : def->body, &Level::connects,
                     &BlockPlace::connects, add);
    if (def != nullptr) return statements;
    for (const Level& run : netlist.alters) {
        ++alter;
        for_each_written(run, &Level::connects, &BlockPlace::connects, add);
    }
    return statements;
}

bool subckt_text(const Session& session, string_view name, const Page& page, SubcktText& answer,
                 QueryError& error) {
    const SubcktDef* found = nullptr;
    if (!find_subckt(session, name, found, error)) return false;
    const SubcktDef& def = *found;
    const string_view file = def.file->text;
    const Span written = def.def->text;

    // Whole lines, up to the last line with text
    const std::size_t from = written.start;
    std::size_t start = from == 0 ? string_view::npos : file.rfind('\n', from - 1);
    start = start == string_view::npos ? 0 : start + 1;
    const std::size_t last = from + trim_end(file.substr(from, written.len)).size();
    std::size_t end = file.find('\n', last);
    if (end == string_view::npos) end = file.size();
    const string_view text = file.substr(start, end - start);

    // The line of the `.subckt` in the file
    const std::uint32_t text_line = session.loc(def.file, written.line).line;
    const auto last_line = static_cast<std::uint32_t>(
        written.line + std::count(file.begin() + static_cast<std::ptrdiff_t>(from),
                                  file.begin() + static_cast<std::ptrdiff_t>(last), '\n'));
    const std::uint32_t last_file_line = session.loc(def.file, last_line).line;
    PageRange range;
    if (last_file_line - text_line == last_line - written.line) {
        if (!text_lines(text, page, range, answer.lines, error)) return false;
    } else {
        // An included DSPF left lines of the file out: read them again.
        const std::size_t total = last_file_line + 1 - text_line;
        if (!page_range(total, page, range, error)) return false;
        answer.lines = paged<string>(range, page);
        const auto first = static_cast<std::uint32_t>(text_line + range.first);
        const auto count = static_cast<std::uint32_t>(range.last - range.first);
        if (count > 0 &&
            !dspf_lines(session, *def.file, first, first + count - 1, answer.lines.items, error)) {
            return false;
        }
    }
    std::size_t includes = 0;
    std::size_t at = 0;
    string_view line;
    while (next_line(text, at, line)) {
        if (is_include_line(line)) ++includes;
    }

    answer.name = qualified_name(def);
    answer.loc = session.loc(def.file, written.line);
    const std::size_t first_line = text_line + range.first;
    answer.first_line =
        first_line > UINT32_MAX ? UINT32_MAX : static_cast<std::uint32_t>(first_line);

    answer.caveats.clear();
    if (!def.replaced.empty()) answer.caveats.push_back(replaced_caveat(session, def));
    for (string& caveat : alter_caveats(session, def)) answer.caveats.push_back(std::move(caveat));
    bool missing_ends = false;
    for (const NetlistDiagnostic& d : session.netlist().diagnostics) {
        missing_ends =
            missing_ends || (d.diagnostic.kind == DiagnosticKind::MissingEnds &&
                             d.file == def.file && d.diagnostic.pos.line == written.line);
    }
    if (missing_ends) {
        answer.caveats.push_back("The definition has no `.ends` (diagnostic `missing_ends`): the "
                                 "text goes to the `.end` line or to the end of the file");
    }
    if (includes > 0) {
        answer.caveats.push_back("The text has " + std::to_string(includes) +
                                 " `.include` or `.lib` line" + plural(includes, "", "s") +
                                 ": this answer does not show the text of those files. "
                                 "`subckt_info` gives the elements that they add");
    }
    return true;
}

} // namespace spice::query
