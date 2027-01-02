// The paths of the answers: the errors of a path in words, its scopes, and
// the caveats of its reading and of its lines.
#include "query/paths.h"

#include <algorithm>

#include "dspf/files.h"
#include "dspf/flat_path.h"
#include "dspf/included.h"
#include "hier/instance.h"
#include "models/instance_nodes.h"
#include "query/element.h"
#include "query/other_runs.h"
#include "query/show.h"
#include "text/chars.h"
#include "text/close_names.h"
#include "text/number_text.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

// The path up to `end`, in lower case, ticked
string shown_to(string_view full, std::size_t end) {
    return ticked(ascii_lower(full.substr(0, std::min(end, full.size()))));
}

// The name of the path that starts at `at`
string_view segment(string_view full, std::size_t at) {
    const string_view rest = full.substr(std::min(at, full.size()));
    return rest.substr(0, rest.find('.'));
}

bool not_followed(const PathError& e, string_view full, QueryError& error) {
    const string shown = shown_to(full, e.at + without_escapes(e.line->name()).size());
    return bad_argument(error, no_instance(shown, e.error.name, e.error) +
                                   ": the path cannot go on below it");
}

} // namespace

bool path_error(dspf::DspfFiles& files, const PathError& e, string_view asked,
                QueryError& error) {
    using Kind = PathError::Kind;
    // (the places of the error are in the path without its escapes)
    const string full = without_escapes(trim(asked));
    switch (e.kind) {
    case Kind::EndsWithDot:
        return bad_argument(error, "the path `" + full +
                                       "` ends with `.`: name an element after it");
    case Kind::NoSuchName: {
        const string prefix = ascii_lower(full.substr(0, e.at));
        std::vector<NameChoice> names;
        for (const ElementLine* line : elements_of(PathLevel{nullptr, e.level, &e.branches})) {
            names.push_back({line->name(), prefix + name_key(line->name())});
        }
        // the parasitic lines of an included DSPF are elements too
        dspf::ReadError unread;
        const dspf::ParasiticLines* lines =
            e.dspf == nullptr ? nullptr : files.parasitics(e.dspf->file(), unread);
        for (std::size_t k = 0; lines != nullptr && k < lines->lines.size(); ++k) {
            const dspf::ParasiticLine& line = lines->lines[k];
            if (!e.dspf->holds_file_block(line.block)) continue;
            const string_view name = lines->words(line).name;
            names.push_back({name, prefix + ascii_lower(name)});
        }
        return not_found(error, "element", full, closest_names(segment(full, e.at), names));
    }
    case Kind::NotAnInstance:
        return bad_argument(error,
                            shown_to(full, e.at + without_escapes(e.line->name()).size()) +
                                " is a " +
                                       kind_name(e.line->kind(), e.line->name()) +
                                       ", not a subckt instance: the path cannot go on below it");
    case Kind::NotFollowed: return not_followed(e, full, error);
    case Kind::Hidden: {
        const string element = name_key(e.line->name());
        const string name = ascii_lower(full.substr(0, e.at)) + element;
        const string holder = shown_to(full, e.at - 1) + " (a " + ticked(def_name(e.def)) + ")";
        const string owner = " (a " + ticked(def_name(e.owner)) + ")";
        if (e.owner_at != e.at) { // `path_element_dot_owner`
            return bad_argument(error, ticked(name) + " is the device " + ticked(element) +
                                           " of " + holder + ", and HSPICE does not find it: " +
                                           shown_to(full, e.owner_at - 1) + " is an instance" +
                                           owner + " with no element " +
                                           ticked(ascii_lower(full.substr(e.owner_at))));
        }
        // `hier_dotted_collision_hidden`
        return bad_argument(error, ticked(name) + " is in a later instance with the full name " +
                                       holder +
                                       ": HSPICE gives that name to the instance it creates "
                                       "first" +
                                       owner + ", which has no such element");
    }
    case Kind::TooManyReadings:
        return bad_argument(error, "the path `" + full +
                                       "` has too many readings: more than " +
                                       std::to_string(kMaxPathInstances) +
                                       " instances have full names that are "
                                       "prefixes of it (instance names with a `.`, nested "
                                       "definitions used in very many combinations)");
    case Kind::ParasiticNotInstance:
        return bad_argument(error, shown_to(full, e.at + segment(full, e.at).size()) + " is a " +
                                       kind_name(e.parasitic->letter) +
                                       ", not a subckt instance: the path cannot go on below it");
    case Kind::DspfUnreadable: {
        dspf::ReadError why;
        why.changed = e.changed;
        why.message = e.read_error;
        return dspf_unread(error, e.dspf->path(), why);
    }
    }
    return bad_argument(error, "the path `" + string(full) + "` names no element");
}

namespace {

// A line of the path and the definition that holds it
struct PathLine {
    const ElementLine* line = nullptr;
    const SubcktDef* holder = nullptr; // null: the top level
    const PathLevel* level = nullptr;
};

// The X lines of the instances, then the element
std::vector<PathLine> lines_of(const FoundPath& found) {
    std::vector<PathLine> lines;
    for (std::size_t k = found.root_levels; k < found.steps.size(); ++k) {
        lines.push_back({found.steps[k].line, found.steps[k - 1].def, &found.levels[k - 1]});
    }
    if (found.element != nullptr && !found.makes_instance && found.parasitic == nullptr) {
        const std::size_t k = found.element_level();
        lines.push_back({found.element, found.steps[k].def, &found.levels[k]});
    }
    return lines;
}

} // namespace

bool has_root(const Session& session, string_view path, PathWant want, QueryError& error) {
    const string_view full = trim(path);
    const bool any = want == PathWant::Element || (!full.empty() && full != ".");
    if (session.root_kind() != RootKind::None || !any) return true;
    return bad_argument(error, "the deck has no top-level instances (a bare netlist), so instance "
                               "paths have no root: load it with `top` set to a subckt name");
}

bool find_path(const Session& session, Readers& readers, string_view path, PathWant want,
               FoundPath& found, QueryError& error) {
    if (!has_root(session, path, want, error)) return false;
    PathError failed;
    if (!dspf::find_path(readers.paths, readers.dspf, session.root(), path, want, found, failed)) {
        return path_error(readers.dspf, failed, path, error);
    }
    if (want == PathWant::Element && found.element == nullptr && found.parasitic == nullptr) {
        return bad_argument(error, "the path is empty: it names the root, not an element");
    }
    return true;
}

string device_named(const FoundPath& found, string_view asked, const char* tool) {
    string shown = found.path;
    string kind;
    if (found.parasitic != nullptr) { // (`path` is that of its instance)
        shown = ascii_lower(trim(asked));
        kind = kind_name(found.parasitic->letter);
    } else if (found.element != nullptr && found.element->kind() != RecordKind::SubcktCall) {
        kind = kind_name(found.element->kind(), found.element->name());
    } else {
        return string();
    }
    return ticked(shown) + " is a " + kind +
           ", not a subckt instance: give the path of the instance that holds it (or use " + tool +
           ")";
}

bool is_scope(const FoundPath& found, string_view asked, QueryError& error) {
    if (found.flat.kind == FlatReading::Kind::Names) {
        const string lower = ascii_lower(trim(asked));
        const dspf::IncludedDspf& dspf = *found.flat.dspf;
        const string at = found.flat.at == 0 ? string("the top level")
                                             : ticked(lower.substr(0, found.flat.at - 1));
        return bad_argument(error,
                            ticked(lower) + " is no instance: the DSPF " + ticked(dspf.path()) +
                                ", included as the netlist of " + ticked(def_name(dspf.def())) +
                                ", flattens the levels below " + at +
                                ", so this level has no parameter scope of its own: its devices "
                                "are elements of " +
                                at + " whose names hold the path " +
                                ticked(found.flat.prefix + "…") +
                                " (resolve_element reads them), and the parameters there are "
                                "those of " +
                                at);
    }
    const string device = device_named(found, asked, "resolve_element for its parameters");
    if (!device.empty()) return bad_argument(error, device);
    if (found.element == nullptr || found.makes_instance) return true;
    if (found.binds_to == nullptr) {
        const ElementLine& line = *found.element;
        return bad_argument(error, ticked(found.path) + " calls subckt " +
                                       ticked(line.text(line.subckt_call().subckt)) +
                                       ", which has no visible definition on this path "
                                       "(diagnostic `unresolved_subckt`): it has no scope");
    }
    return bad_argument(error, instance_problem(found) + ": it has no scope");
}

bool find_way(const Session& session, string_view path, Way& way, QueryError& error) {
    way.clear();
    if (trim(path).empty()) return true;
    return session.with_readers([&](Readers& readers) {
        FoundPath found;
        if (!find_path(session, readers, path, PathWant::Instance, found, error) ||
            !is_scope(found, path, error)) {
            return false;
        }
        const Circuit& circuit = session.circuit();
        const Cell* cell = &circuit.cells[circuit.root_cell];
        for (std::size_t k = found.root_levels; k < found.steps.size(); ++k) {
            const std::vector<Call>& calls = cell->calls;
            const auto call = std::find_if(calls.begin(), calls.end(), [&](const Call& c) {
                return c.line == found.steps[k].line;
            });
            if (call == calls.end()) {
                return bad_argument(error, ticked(scope_name(found, k)) +
                                               " is not in the circuit (query `diagnostics`)");
            }
            way.push_back(&*call);
            cell = &circuit.cells[call->cell];
        }
        return true;
    });
}

string scope_name(const FoundPath& found, std::size_t level) {
    if (level == 0) return string();
    const PathStep& step = found.steps[level];
    if (level < found.root_levels) return "(" + def_name(step.def) + ")";
    return found.path.substr(0, std::min(step.name_length, found.path.size()));
}

std::vector<string> reading_caveats(const FoundPath& found, string_view asked) {
    std::vector<string> caveats;
    const string lower = ascii_lower(trim(asked));
    if (found.flat.kind == FlatReading::Kind::Element) {
        const dspf::IncludedDspf& dspf = *found.flat.dspf;
        const string at = found.flat.at == 0 ? string("the top level")
                                             : ticked(lower.substr(0, found.flat.at - 1));
        caveats.push_back(ticked(lower) + " names no element as written: it is read as " +
                          ticked(found.path) + ", because the DSPF " + ticked(dspf.path()) +
                          ", included as the netlist of " + ticked(def_name(dspf.def())) +
                          ", flattens the levels below " + at + " into names joined by " +
                          ticked(dspf.chars().divider) +
                          " (its `*|DIVIDER`; not probed in HSPICE)");
    }
    std::vector<std::size_t> shared;
    for (std::size_t k = found.root_levels; k < found.steps.size(); ++k) {
        if (found.steps[k].sharing > 1) shared.push_back(k);
    }
    if (!shared.empty()) {
        const PathStep& first = found.steps[shared.front()];
        const std::size_t others = shared.size() - 1;
        string more;
        if (others == 1) more = ", and 1 more full name on the path is shared";
        if (others > 1) {
            more = ", and " + std::to_string(others) + " more full names on the path are shared";
        }
        caveats.push_back(std::to_string(first.sharing) + " instances have the full name " +
                          ticked(found.path.substr(0, first.name_length)) +
                          " (instance names with a `.`)" + more +
                          ": HSPICE gives a full name to the instance it creates first, "
                          "breadth-first, and lists the others as circuit `.`; this answer "
                          "follows it");
    }
    if (found.named > 1) { // `elem_dotted_name_collision`, `hier_dotted_collision_order`
        const char* rule =
            found.pick == PathPick::ElementRule
                ? "HSPICE takes the element of the instance with the longest full name on the "
                  "path"
                : "an instance path names the instance created first";
        caveats.push_back(ticked(found.path) + " names " + std::to_string(found.named) +
                          " elements (names with a `.`): " + rule + "; this answer follows it");
    }
    return caveats;
}

string line_error(const ElementLine& line) {
    for (const Diagnostic& d : line.scope->diagnostics) {
        if (!d.is_warning() && d.pos.line == line.name_span().line) return kind_name(d.kind);
    }
    return "syntax_error";
}

std::vector<string> line_caveats(const FoundPath& found, Readers& readers) {
    std::vector<string> caveats;
    const std::vector<PathLine> lines = lines_of(found);
    Capped errors("line");
    for (const PathLine& at : lines) {
        if (!at.line->has_error()) continue;
        errors.add("the line of " + ticked(at.line->name()) + " has an error (diagnostic " +
                   ticked(line_error(*at.line)) +
                   "), and HSPICE rejects the deck: its nodes are read, and a value after the "
                   "error can be missing");
    }
    errors.add_to(caveats);

    Capped multipliers("line");
    const auto check = [&](const string& name, const EvalResult& m) {
        if (!m.ok || m.value > 0) return;
        multipliers.add(ticked(name) + " has `m=" + plain_text(m.value) +
                        "`: HSPICE rejects a multiplier of zero or less on an instance path "
                        "(diagnostic `m_not_positive`)");
    };
    for (std::size_t k = found.root_levels; k < found.steps.size(); ++k) {
        check(scope_name(found, k),
              instance_multiplier(*found.steps[k].line, *found.levels[k - 1].scope));
    }
    if (found.element != nullptr && !found.makes_instance && found.parasitic == nullptr) {
        PathElement element;
        read_element(readers, found, element);
        for (const ElementValue& value : element.values.values) {
            if (!is_multiplier(value.name)) continue;
            check(found.path, found.levels[element.level].scope->eval(value.value));
        }
    }
    multipliers.add_to(caveats);

    Capped names("name");
    for (const PathLine& at : lines) {
        for (const SameName& same : readers.same_names_of(*at.level)) {
            if (same.first != at.line) continue;
            names.add(ticked(at.line->name()) + " names more than one element line in " +
                      ticked(def_name(at.holder)) +
                      ": HSPICE rejects this deck (diagnostic `duplicate_element`). This answer "
                      "uses the first line");
            break;
        }
    }
    names.add_to(caveats);

    Capped subckts("subckt");
    for (std::size_t k = 1; k < found.steps.size(); ++k) {
        const SubcktDef* def = found.steps[k].def;
        if (def == nullptr || def->replaced.empty()) continue;
        subckts.add(duplicate_subckt(*def));
    }
    subckts.add_to(caveats);
    return caveats;
}

std::vector<string> path_alter_caveats(const Session& session, const FoundPath& found) {
    std::vector<string> caveats;
    if (session.netlist().alters.empty()) return caveats;
    for (std::size_t k = 1; k < found.steps.size(); ++k) {
        const SubcktDef* def = found.steps[k].def;
        if (def != nullptr) append(caveats, subckt_alter_caveats(session, *def));
    }
    for (const PathLine& at : lines_of(found)) {
        if (at.holder == nullptr) append(caveats, line_alter_caveats(session, at.line->name()));
    }
    return caveats;
}

} // namespace spice::query
