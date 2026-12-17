// The paths of the answers: the errors of a path in words, its scopes, and
// the caveats of its reading and of its lines.
#include "query/paths.h"

#include <algorithm>

#include "dspf/files.h"
#include "dspf/included.h"
#include "query/duplicates.h"
#include "query/multiplier.h"
#include "query/other_runs.h"
#include "query/show.h"
#include "text/chars.h"
#include "text/close_names.h"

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
    const string shown = shown_to(full, e.at + e.line->name().size());
    const string below = ": the path cannot go on below it";
    const SelectError& why = e.error;
    switch (why.kind) {
    case SelectError::Kind::NodeCount:
        return bad_argument(error, shown + " has " + counted(why.count, "node", "nodes") +
                                       ", but subckt " + ticked(why.name) + " has " +
                                       counted(why.ports, "port", "ports") +
                                       ": HSPICE rejects the deck (diagnostic "
                                       "`port_count_mismatch`), and the line makes no instance" +
                                       below);
    case SelectError::Kind::Recursive:
        return bad_argument(error, shown + " calls subckt " + ticked(why.name) +
                                       " inside an instance of it: HSPICE rejects the deck "
                                       "(diagnostic `subckt_cycle`)" +
                                       below);
    case SelectError::Kind::TooDeep:
        return bad_argument(error, shown + " is below " + std::to_string(kMaxHierarchyDepth) +
                                       " levels of instances (diagnostic `hierarchy_too_deep`)" +
                                       below);
    default: break;
    }
    return bad_argument(error, shown + " calls subckt " + ticked(why.name) +
                                   ", which has no visible definition on this path (diagnostic "
                                   "`unresolved_subckt`)" +
                                   below);
}

bool path_error(dspf::DspfFiles& files, const PathError& e, string_view asked, string_view full,
                QueryError& error) {
    using Kind = PathError::Kind;
    switch (e.kind) {
    case Kind::EndsWithDot:
        return bad_argument(error, "the path `" + string(full) +
                                       "` ends with `.`: name an element after it");
    case Kind::NoSuchName: {
        const string prefix = ascii_lower(full.substr(0, e.at));
        std::vector<NameChoice> names;
        for (string_view name : e.names) names.push_back({name, prefix + ascii_lower(name)});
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
        return not_found(error, "element", trim_end(trim_start(asked)),
                         closest_names(segment(full, e.at), names));
    }
    case Kind::NotAnInstance:
        return bad_argument(error, shown_to(full, e.at + e.line->name().size()) + " is a " +
                                       kind_name(e.line->kind(), e.line->name()) +
                                       ", not a subckt instance: the path cannot go on below it");
    case Kind::NotFollowed: return not_followed(e, full, error);
    case Kind::Hidden: {
        const string name = ascii_lower(full.substr(0, e.at)) + ascii_lower(e.line->name());
        return bad_argument(error, ticked(name) + " is in a later instance with the full name " +
                                       shown_to(full, e.at - 1) + " (a " +
                                       ticked(def_name(e.def)) +
                                       "): HSPICE gives that name to the instance it creates "
                                       "first (a " +
                                       ticked(def_name(e.owner)) +
                                       "), which has no such element (golden "
                                       "`hier_dotted_collision_hidden`)");
    }
    case Kind::TooManyReadings:
        return bad_argument(error, "the path `" + string(full) +
                                       "` has too many readings: more than " +
                                       std::to_string(e.budget) +
                                       " instances and lookup scopes have full names that are "
                                       "prefixes of it (instance names with a `.`, nested "
                                       "definitions used in very many combinations)");
    case Kind::ParasiticNotInstance: {
        const char* kind =
            e.parasitic->letter == dspf::RcLetter::R ? "a resistor" : "a capacitor";
        return bad_argument(error, shown_to(full, e.at + segment(full, e.at).size()) + " is " +
                                       kind +
                                       ", not a subckt instance: the path cannot go on below it");
    }
    case Kind::DspfUnreadable: {
        const string file = ticked(e.dspf->path());
        if (e.changed) {
            return query_failed(error, QueryError::Kind::SourceChanged,
                                "the DSPF " + file +
                                    " changed since the load: load the deck again to read its "
                                    "parasitic lines");
        }
        return query_failed(error, QueryError::Kind::SourceUnreadable,
                            "the DSPF " + file + " cannot be read again (" + e.read_error +
                                "): its parasitic lines are not given");
    }
    }
    return bad_argument(error, "the path `" + string(full) + "` names no element");
}

// Keeps the first of the texts added, and says how many more there were
class Capped {
  public:
    explicit Capped(const char* what) : what_(what) {}
    void add(string text) {
        if (first_.empty()) {
            first_ = std::move(text);
        } else {
            ++more_;
        }
    }
    void add_to(std::vector<string>& caveats) const {
        if (first_.empty()) return;
        string text = first_;
        if (more_ == 1) {
            text += " (1 more " + string(what_) + " on the path has the same problem)";
        } else if (more_ > 1) {
            text += " (" + std::to_string(more_) + " more " + what_ +
                    "s on the path have the same problem)";
        }
        caveats.push_back(std::move(text));
    }

  private:
    const char* what_;
    string first_;
    std::size_t more_ = 0;
};

// A line of the path and the definition that holds it
struct PathLine {
    const ElementLine* line = nullptr;
    const SubcktDef* holder = nullptr; // null: the top level
    const Level* level = nullptr;
};

// The X lines of the instances, then the element
std::vector<PathLine> lines_of(const FoundPath& found) {
    std::vector<PathLine> lines;
    for (std::size_t k = found.root_levels; k < found.steps.size(); ++k) {
        lines.push_back({found.steps[k].line, found.steps[k - 1].def, found.levels[k - 1].level});
    }
    if (found.element != nullptr && !found.makes_instance && found.parasitic == nullptr) {
        const std::size_t k = found.element_level();
        lines.push_back({found.element, found.steps[k].def, found.levels[k].level});
    }
    return lines;
}

} // namespace

bool find_path(const Session& session, Readers& readers, string_view path, PathWant want,
               FoundPath& found, QueryError& error) {
    const string_view full = trim_end(trim_start(path));
    const bool any = want == PathWant::Element || (!full.empty() && full != ".");
    if (session.root_kind() == RootKind::None && any) {
        return bad_argument(error,
                            "the deck has no top-level instances (a bare netlist), so instance "
                            "paths have no root: load it with `top` set to a subckt name");
    }
    PathError failed;
    if (readers.paths.find(session.root(), path, want, found, failed)) return true;
    return path_error(readers.dspf, failed, path, full, error);
}

string scope_name(const FoundPath& found, std::size_t level) {
    if (level == 0) return string();
    const PathStep& step = found.steps[level];
    if (level < found.root_levels) return "(" + def_name(step.def) + ")";
    return found.path.substr(0, std::min(step.name_length, found.path.size()));
}

std::vector<string> reading_caveats(const FoundPath& found, string_view asked) {
    std::vector<string> caveats;
    const string lower = ascii_lower(trim_end(trim_start(asked)));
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
                          "breadth-first, and lists the others as circuit `.` (golden "
                          "`hier_dotted_collision_order`); this answer follows it");
    }
    if (found.pick == PathPick::DottedName) {
        const std::size_t dot = found.path.rfind('.');
        const string before = found.path.substr(0, dot);
        const string why = found.has_owner ? "the first instance with the full name " +
                                                 ticked(before) + " has no " +
                                                 ticked(found.path.substr(dot + 1))
                                           : "no instance has the full name " + ticked(before);
        caveats.push_back("HSPICE splits an element path at its last `.` (golden "
                          "`elem_dotted_name_collision`), and " +
                          why +
                          ": this answer is a device with a `.` in its name. Not probed: HSPICE "
                          "may not find it");
    } else if (found.named > 1) {
        const char* rule =
            found.pick == PathPick::ElementRule
                ? "HSPICE splits an element path at its last `.` and takes the element of the "
                  "first instance with the full name before it (golden "
                  "`elem_dotted_name_collision`)"
                : "an instance path names the instance created first (golden "
                  "`hier_dotted_collision_order`)";
        caveats.push_back(ticked(found.path) + " names " + std::to_string(found.named) +
                          " elements (names with a `.`): " + rule + "; this answer follows it");
    }
    return caveats;
}

std::vector<string> line_caveats(const FoundPath& found, Readers& readers) {
    std::vector<string> caveats;
    const std::vector<PathLine> lines = lines_of(found);
    Capped multipliers("line");
    for (const PathLine& at : lines) {
        string written;
        if (!m_not_positive(*at.line, written)) continue;
        multipliers.add(ticked(at.line->name()) + " has `m=" + written +
                        "`: HSPICE rejects a multiplier of zero or less on an instance path "
                        "(diagnostic `m_not_positive`)");
    }
    multipliers.add_to(caveats);

    Capped names("name");
    for (const PathLine& at : lines) {
        for (const DuplicateName& dup : readers.duplicates_of(*at.level)) {
            if (dup.first != at.line) continue;
            const char* why =
                dup.in_branch ? "the lines can be in different `.if` branches"
                              : "HSPICE rejects this deck";
            names.add(ticked(at.line->name()) + " names more than one element line in " +
                      ticked(def_name(at.holder)) + ": " + why +
                      " (diagnostic `duplicate_element`). This answer uses the first line");
            break;
        }
    }
    names.add_to(caveats);

    Capped subckts("subckt");
    for (std::size_t k = 1; k < found.steps.size(); ++k) {
        const SubcktDef* def = found.steps[k].def;
        if (def == nullptr || def->replaced.empty()) continue;
        subckts.add("HSPICE rejects this deck: subckt " + ticked(def_name(def)) +
                    " is defined more than once (golden `dup_subckt`). Queries use the last "
                    "definition");
    }
    subckts.add_to(caveats);
    return caveats;
}

std::vector<string> path_alter_caveats(const Session& session, const FoundPath& found) {
    std::vector<string> caveats;
    if (session.netlist().alters.empty()) return caveats;
    auto add = [&](std::vector<string> more) {
        for (string& caveat : more) caveats.push_back(std::move(caveat));
    };
    for (std::size_t k = 1; k < found.steps.size(); ++k) {
        if (found.steps[k].def != nullptr) add(subckt_alter_caveats(session, *found.steps[k].def));
    }
    for (const PathLine& at : lines_of(found)) {
        if (at.holder == nullptr) add(line_alter_caveats(session, at.line->name()));
    }
    return caveats;
}

} // namespace spice::query
