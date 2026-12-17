// The instances, nets and pins that the net answers read.
#include "query/nets.h"

#include <algorithm>
#include <utility>

#include "hier/instance.h"
#include "query/duplicates.h"
#include "query/multiplier.h"
#include "query/show.h"
#include "text/chars.h"
#include "text/close_names.h"
#include "text/name_set.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

string_view trimmed(string_view text) { return trim_end(trim_start(text)); }

string instance_at(string_view path) { return path.empty() ? "the top level" : ticked(path); }

// ------------------------------------------------------------ the scope

// The path asked up to the end of the name of `line`, which starts at `at`
string line_path(string_view path, std::size_t at, const ElementLine& line) {
    return string(path.substr(0, at)) + ascii_lower(line.name());
}

string callee(const ElementLine& line) {
    return string(line.text(line.subckt_call().subckt));
}

// Why the X line at `path` makes no instance; `then` ends the sentence
string not_followed(const string& path, const ElementLine& line, const SelectError& why,
                    const SubcktDef* bound, const char* then) {
    const string def = bound != nullptr ? def_name(bound) : callee(line);
    switch (why.kind) {
    case SelectError::Kind::NodeCount:
        return ticked(path) + " has " + std::to_string(why.count) + " nodes, but subckt " +
               ticked(def) + " has " + std::to_string(why.ports) +
               " ports: HSPICE rejects the deck (diagnostic `port_count_mismatch`), and the line "
               "makes no instance: " +
               then;
    case SelectError::Kind::Recursive:
        return ticked(path) + " calls subckt " + ticked(def) +
               ", inside an instance of it: HSPICE rejects a deck where an instance path goes "
               "through a cycle (diagnostic `subckt_cycle`), and the walk does not go below "
               "the line: " +
               then;
    case SelectError::Kind::TooDeep:
        return ticked(path) + " calls subckt " + ticked(def) + " below " +
               std::to_string(kMaxHierarchyDepth) +
               " levels of instances (diagnostic `hierarchy_too_deep`), and the walk does not "
               "go below the line: " +
               then;
    default: break;
    }
    return ticked(path) + " calls subckt " + ticked(callee(line)) +
           ", which has no visible definition on this path (diagnostic `unresolved_subckt`): " +
           then;
}

bool reread_failed(const dspf::IncludedDspf& dspf, const dspf::ReadError& why,
                   QueryError& error) {
    const string file = ticked(dspf.file().file->path);
    if (why.changed) {
        return query_failed(error, QueryError::Kind::SourceChanged,
                            "the DSPF " + file +
                                " changed since the load (its size or its modification time): "
                                "the lines of its blocks cannot be read again. Load the deck "
                                "again");
    }
    return query_failed(error, QueryError::Kind::SourceUnreadable,
                        "the DSPF " + file + " cannot be read again (" + why.message +
                            "): the lines of its blocks are not given");
}

bool path_failed(NetQuestion& question, const PathError& e, const string& path,
                 QueryError& error) {
    switch (e.kind) {
    case PathError::Kind::EndsWithDot:
        return bad_argument(error, "the path " + ticked(path) +
                                       " ends with `.`: name an element after it");
    case PathError::Kind::NoSuchName: {
        const string above = path.substr(0, e.at);
        const string_view rest = string_view(path).substr(e.at);
        std::vector<string> shown;
        for (string_view name : e.names) shown.push_back(above + ascii_lower(name));
        std::vector<NameChoice> names;
        for (std::size_t k = 0; k < shown.size(); ++k) {
            names.push_back({e.names[k], shown[k]});
        }
        return not_found(error, "element", path,
                         closest_names(rest.substr(0, rest.find('.')), names));
    }
    case PathError::Kind::NotAnInstance:
        return bad_argument(error, ticked(line_path(path, e.at, *e.line)) + " is a " +
                                       kind_name(e.line->kind(), e.line->name()) +
                                       ", not a subckt instance: the path cannot go on below it");
    case PathError::Kind::NotFollowed:
        return bad_argument(error, not_followed(line_path(path, e.at, *e.line), *e.line, e.error,
                                                nullptr, "the path cannot go on below it"));
    case PathError::Kind::Hidden:
        return bad_argument(error,
                            ticked(line_path(path, e.at, *e.line)) +
                                " is in a later instance with the full name " +
                                ticked(path.substr(0, e.at - 1)) + " (a " +
                                ticked(def_name(e.def)) +
                                "): HSPICE gives that name to the instance it creates first (a " +
                                ticked(def_name(e.owner)) +
                                "), which has no such element (golden "
                                "`hier_dotted_collision_hidden`)");
    case PathError::Kind::TooManyReadings:
        return bad_argument(error, "the path " + ticked(path) +
                                       " has too many readings: more than " +
                                       std::to_string(kMaxPathInstances) +
                                       " instances have full names that are prefixes of it "
                                       "(instance names with a `.`)");
    case PathError::Kind::ParasiticNotInstance: {
        QueryError unread;
        const dspf::ParasiticLines* lines = question.parasitic_lines(*e.dspf, unread);
        const string name = lines != nullptr ? string(lines->words(*e.parasitic).name) : "";
        const char* kind = e.parasitic->letter == dspf::RcLetter::R ? "resistor" : "capacitor";
        return bad_argument(error, ticked(path.substr(0, e.at) + ascii_lower(name)) + " is a " +
                                       kind +
                                       ", not a subckt instance: the path cannot go on below it");
    }
    case PathError::Kind::DspfUnreadable: {
        dspf::ReadError why;
        why.changed = e.changed;
        why.message = e.read_error;
        return reread_failed(*e.dspf, why, error);
    }
    }
    return false;
}

// "N instances have the full name ...", "`p` names N elements ..."
void dotted_caveats(const FoundPath& found, std::vector<string>& caveats) {
    std::size_t shared = 0;
    const PathStep* first = nullptr;
    for (std::size_t k = found.root_levels; k < found.steps.size(); ++k) {
        if (found.steps[k].sharing < 2) continue;
        if (first == nullptr) first = &found.steps[k];
        ++shared;
    }
    if (first != nullptr) {
        string more;
        if (shared == 2) more = ", and 1 more full name on the path is shared";
        if (shared > 2) {
            more = ", and " + std::to_string(shared - 1) +
                   " more full names on the path are shared";
        }
        caveats.push_back(std::to_string(first->sharing) + " instances have the full name " +
                          ticked(found.path.substr(0, first->name_length)) +
                          " (instance names with a `.`)" + more +
                          ": HSPICE gives a full name to the instance it creates first, "
                          "breadth-first, and lists the others as circuit `.` (golden "
                          "`hier_dotted_collision_order`); this answer follows it");
    }
    if (found.named > 1) {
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
}

// `m` <= 0 on an X line of the path, a name of more than one line, a
// definition that replaces another
void path_caveats(const Session& session, const NetChain& chain,
                  std::vector<string>& caveats) {
    Capped multipliers("line");
    Capped duplicates("name");
    Capped replaced("subckt");
    for (std::size_t k = 0; k < chain.levels.size(); ++k) {
        const NetInstance& at = chain.levels[k];
        if (at.line != nullptr) {
            const ElementLine& x = *at.line;
            string m;
            if (m_not_positive(x, m)) {
                multipliers.add(ticked(x.name()) + " has `m=" + m +
                                "`: HSPICE rejects a multiplier of zero or less on an instance "
                                "path (diagnostic `m_not_positive`)");
            }
            const SubcktDef* holder = chain.levels[k - 1].def;
            const Level& level = *chain.levels[k - 1].path.back().level;
            if (session.repeated_names(level).has(x.name())) {
                for (const DuplicateName& dup : duplicate_names(level)) {
                    if (!equals_ignore_case(dup.first->name(), x.name())) continue;
                    const char* why = dup.in_branch
                                          ? "one of the lines is in an `.if` branch, so an "
                                            "instance may read only one of them"
                                          : "HSPICE rejects this deck";
                    duplicates.add(ticked(x.name()) + " names more than one element line in " +
                                   ticked(def_name(holder)) + ": " + why +
                                   " (diagnostic `duplicate_element`). This answer uses the "
                                   "first line");
                    break;
                }
            }
        }
        if (at.def != nullptr && !at.def->replaced.empty()) {
            replaced.add("HSPICE rejects this deck: subckt " + ticked(def_name(at.def)) +
                         " is defined more than once (golden `dup_subckt`). Queries use the last "
                         "definition");
        }
    }
    multipliers.add_to(caveats);
    duplicates.add_to(caveats);
    replaced.add_to(caveats);
}

} // namespace

// ------------------------------------------------------------- question

NetQuestion::NetQuestion(const Session& session)
    : session_(session),
      globals_(global_keys(session.netlist().top, session.top().active)),
      selector_(session.netlist().top, session.top().active.branches) {}

bool NetQuestion::find_path(string_view path, FoundPath& found, PathError& error) {
    const bool ok = session_.with_paths([&](PathFinder& finder) {
        return finder.find(session_.root(), path, PathWant::Instance, found, error);
    });
    if (ok) {
        for (PathLevel& level : found.levels) selector_.enter(level);
    }
    return ok;
}

const std::vector<const dspf::IncludedDspf*>& NetQuestion::included(const SubcktDef* def) {
    for (const auto& known : included_) {
        if (known.first == def) return known.second;
    }
    included_.emplace_back(
        def, session_.with_dspf([&](dspf::DspfFiles& files) { return files.included_in(def); }));
    return included_.back().second;
}

const dspf::ParasiticLines* NetQuestion::parasitic_lines(const dspf::IncludedDspf& dspf,
                                                         QueryError& error) {
    const dspf::IncludedFile* file = &dspf.file();
    for (const auto& known : lines_) {
        if (known.first == file) return known.second;
    }
    dspf::ReadError why;
    const dspf::ParasiticLines* lines = session_.with_dspf(
        [&](dspf::DspfFiles& files) { return files.parasitics(*file, why); });
    if (lines == nullptr) {
        reread_failed(dspf, why, error);
        return nullptr;
    }
    lines_.emplace_back(file, lines);
    return lines;
}

const std::vector<dspf::BackAnnotated>& NetQuestion::back_annotated() {
    return *session_.with_dspf([&](dspf::DspfFiles& files) { return &files.back_annotated(); });
}

bool NetQuestion::any_dspf() {
    if (!any_known_) {
        any_known_ = true;
        has_any_ = session_.with_dspf([&](dspf::DspfFiles& files) {
            return !files.included().empty() || !files.back_annotated().empty();
        });
    }
    return has_any_;
}

NetInstance NetQuestion::child(const NetInstance& above, const ElementLine& line,
                               const SubcktDef& def) {
    NetInstance made;
    made.def = &def;
    made.line = &line;
    const string name = ascii_lower(line.name());
    made.name = above.name.empty() ? name : above.name + "." + name;
    ActiveBranches active;
    ParamScope scope = instance_scope(*above.path.back().scope, def, &line, active);
    made.scope.reset(new LevelScope{std::move(scope), std::move(active)});
    made.path = above.path;
    PathLevel level;
    level.scope = &made.scope->scope;
    level.level = &def.body;
    level.branches = &made.scope->active.branches;
    selector_.enter(level);
    made.path.push_back(level);
    return made;
}

// ---------------------------------------------------------------- chain

bool net_chain(NetQuestion& question, string_view scope_path, NetChain& chain, QueryError& error) {
    chain = NetChain{};
    const string_view asked = trimmed(scope_path);
    const Session& session = question.session();
    if (session.root_kind() == RootKind::None && !asked.empty() && asked != ".") {
        return bad_argument(error, "the deck has no top-level instances (a bare netlist), so "
                                   "instance paths have no root: load it with `top` set to a "
                                   "subckt name");
    }
    FoundPath& found = chain.found;
    PathError failed;
    const string path = ascii_lower(asked);
    if (!question.find_path(asked, found, failed)) {
        return path_failed(question, failed, path, error);
    }
    const bool flat = found.flat.kind == FlatReading::Kind::Names;
    if (found.element != nullptr && !flat) {
        const ElementLine& end = *found.element;
        if (end.kind() != RecordKind::SubcktCall || found.flat.kind != FlatReading::Kind::None) {
            return bad_argument(error, ticked(found.path) + " is a " +
                                           kind_name(end.kind(), end.name()) +
                                           ", not a subckt instance: give the path of the "
                                           "instance that holds it (or use element_info for its "
                                           "nets)");
        }
        if (!found.makes_instance) {
            return bad_argument(error, not_followed(found.path, end, found.not_followed,
                                                    found.binds_to, "it has no nets"));
        }
    }
    if (found.parasitic != nullptr) {
        const char* kind = found.parasitic->letter == dspf::RcLetter::R ? "resistor" : "capacitor";
        return bad_argument(error, ticked(found.path) + " is a " + kind +
                                       ", not a subckt instance: give the path of the instance "
                                       "that holds it (or use element_info for its nets)");
    }
    const std::size_t root = found.root_levels - 1;
    for (std::size_t k = root; k < found.levels.size(); ++k) {
        NetInstance level;
        const auto end = found.levels.begin() + static_cast<std::ptrdiff_t>(k + 1);
        level.path.assign(found.levels.begin(), end);
        level.def = found.steps[k].def;
        level.line = k == root ? nullptr : found.steps[k].line;
        level.name = found.path.substr(0, found.steps[k].name_length);
        level.start = k == root;
        chain.levels.push_back(std::move(level));
    }
    if (flat) {
        const dspf::IncludedDspf& dspf = *found.flat.dspf;
        const string at = instance_at(chain.end().name);
        chain.flat_prefix = found.flat.prefix;
        chain.caveats.push_back(ticked(path) + " is no instance: the DSPF " +
                                ticked(dspf.file().file->path) + ", included as the netlist of " +
                                ticked(def_name(dspf.def())) + ", flattens the levels below " +
                                at + ", so the answer is in " + at +
                                " with the names that start with " + ticked(found.flat.prefix) +
                                " (not probed in HSPICE)");
    } else {
        dotted_caveats(found, chain.caveats);
    }
    path_caveats(session, chain, chain.caveats);
    return true;
}

// ----------------------------------------------------------------- view

namespace {

// The nodes of the DSPF files of a level that has `.connect` statements: the
// statements can join them
std::vector<string_view> dspf_nodes(const PathLevel& level,
                                    const std::vector<const dspf::IncludedDspf*>& files) {
    std::vector<string_view> nodes;
    if (files.empty() ||
        in_order(*level.level, *level.branches, &Level::connects, &BlockPlace::connects).empty()) {
        return nodes;
    }
    for (const dspf::IncludedDspf* file : files) {
        for (std::size_t k = 0; k < file->blocks(); ++k) {
            nodes.emplace_back(file->block(k).net.name);
            for (string_view node : file->nodes_of(k)) nodes.push_back(node);
        }
    }
    return nodes;
}

} // namespace

InstanceView::InstanceView(NetQuestion& question, const NetInstance& instance)
    : instance_(instance), dspf_(question.included(instance.def)),
      nets_(instance.path, instance.def, instance.start, question.selector(), question.globals(),
            dspf_nodes(instance.path.back(), dspf_)) {}

dspf::LogicalNet InstanceView::logical_net(string_view node) const {
    return dspf::logical_net(dspf(), nets_.joins(), node);
}

std::vector<std::size_t> InstanceView::ports_on(const dspf::LogicalNet& net) const {
    const string key = net_key(net);
    if (dspf() == nullptr) return nets_.ports_on(key);
    std::vector<std::size_t> on;
    for (std::size_t p = 0; p < nets_.ports().size(); ++p) {
        if (net_key(logical_net(nets_.ports()[p])) == key) on.push_back(p);
    }
    return on;
}

std::vector<LinePin> InstanceView::pins_on(const dspf::LogicalNet& net) const {
    std::vector<string> keys;
    for (const string& node : net.nodes) {
        string key = nets_.net_of(node);
        if (std::find(keys.begin(), keys.end(), key) == keys.end()) keys.push_back(std::move(key));
    }
    return nets_.pins_on(keys);
}

string InstanceView::spelling(const dspf::LogicalNet& net, string_view node) const {
    const string key = node_key(node);
    if (net_key(net) == "0") return key == "0" ? string(node) : "0";
    if (net.dspf != nullptr || node_key(net.name) != key) return net.name;
    for (string_view port : nets_.ports()) {
        if (node_key(port) == key) return string(port);
    }
    std::vector<string_view> written;
    for (const ElementLine* line : nets_.elements()) {
        written.clear();
        nets_.nodes(*line, written);
        for (string_view name : written) {
            if (node_key(name) == key) return string(name);
        }
    }
    return {};
}

std::vector<string_view> InstanceView::nodes(std::size_t k) const {
    std::vector<string_view> written;
    nets_.nodes(*nets_.elements()[k], written);
    return written;
}

string net_key(const dspf::LogicalNet& net) { return node_key(net.name); }

// ------------------------------------------------------------ find_net

namespace {

// What the parasitic lines say of a node with no pin
struct NodeFacts {
    bool has_block = false;
    std::uint32_t block = 0; // of the first DSPF, the first that holds the node
    bool touched = false;    // a parasitic line has a pin on it
    string spelled;          // on the first line that names it; empty: none
    std::vector<string> close;
};

// The block `k` of `dspf` for the block `index` of its file
bool local_block(const dspf::IncludedDspf& dspf, std::uint32_t index, std::uint32_t& k) {
    for (std::uint32_t b = 0; b < dspf.blocks(); ++b) {
        if (dspf.file_block(b) == index) {
            k = b;
            return true;
        }
    }
    return false;
}

bool node_facts(NetQuestion& question, const InstanceView& view, string_view asked,
                NodeFacts& facts, QueryError& error) {
    NameSet close;
    bool is_first = true;
    for (const dspf::IncludedDspf* dspf : view.all_dspf()) {
        const dspf::ParasiticLines* lines = question.parasitic_lines(*dspf, error);
        if (lines == nullptr) return false;
        // the first block that holds the node, by its records or its pins
        std::uint32_t first = UINT32_MAX;
        if (is_first) {
            for (std::uint32_t k = 0; k < dspf->blocks() && first == UINT32_MAX; ++k) {
                for (string_view node : dspf->nodes_of(k)) {
                    if (equals_ignore_case(node, asked)) first = k;
                }
            }
        }
        for (const dspf::ParasiticLine& line : lines->lines) {
            if (line.pin == dspf::Pin::None || !dspf->holds_file_block(line.block)) continue;
            const dspf::RcWords words = lines->words(line);
            for (std::size_t n = 0; n < 2; ++n) {
                const string_view node = words.nodes[n];
                if (!equals_ignore_case(node, asked)) {
                    if (!close.has(node)) close.add(node);
                    continue;
                }
                facts.touched = true;
                if (facts.spelled.empty()) facts.spelled = string(node);
                std::uint32_t k = 0;
                if (is_first && dspf::pin_holds(line.pin, n) &&
                    local_block(*dspf, line.block, k) && k < first) {
                    first = k;
                }
            }
        }
        if (first != UINT32_MAX) {
            facts.has_block = true;
            facts.block = first;
        }
        is_first = false;
    }
    std::vector<NameChoice> choices;
    for (std::size_t k = 0; k < close.size(); ++k) {
        choices.push_back({close.name(k), string(close.name(k))});
    }
    facts.close = closest_names(asked, choices);
    return true;
}

// The nodes of block `k` (records and parasitic pins), ground only in the
// ground block. False for a block over the held size.
bool block_nodes(NetQuestion& question, const dspf::IncludedDspf& dspf, std::uint32_t k,
                 NameSet& nodes, QueryError& error) {
    const dspf::DspfNet& net = dspf.block(k).net;
    if (net.unchecked) {
        return query_failed(error, QueryError::Kind::OverLimit,
                            "the `*|NET " + net.name + "` block of " +
                                ticked(dspf.file().file->path) + " is larger than the " +
                                std::to_string(dspf::kBlockLimit >> 20) +
                                " MiB that the loader holds for one block (diagnostic "
                                "`dspf_block_too_large`): its lines are not listed");
    }
    const bool of_ground = is_ground_name(net.name);
    auto add = [&](string_view name) {
        if (of_ground || !is_ground_name(name)) nodes.add(name);
    };
    for (string_view node : dspf.nodes_of(k)) add(node);
    const dspf::ParasiticLines* lines = question.parasitic_lines(dspf, error);
    if (lines == nullptr) return false;
    const std::uint32_t index = dspf.file_block(k);
    for (const dspf::ParasiticLine& line : lines->lines) {
        if (line.block != index || line.pin == dspf::Pin::None) continue;
        const dspf::RcWords words = lines->words(line);
        for (std::size_t n = 0; n < 2; ++n) {
            if (dspf::pin_holds(line.pin, n)) add(words.nodes[n]);
        }
    }
    return true;
}

// The parasitic pins on `nodes`, of every included DSPF of the definition,
// in file order
bool parasitic_pins(NetQuestion& question, const InstanceView& view, const NameSet& nodes,
                    std::vector<ParasiticPin>& pins, QueryError& error) {
    for (const dspf::IncludedDspf* dspf : view.all_dspf()) {
        const dspf::ParasiticLines* lines = question.parasitic_lines(*dspf, error);
        if (lines == nullptr) return false;
        for (const dspf::ParasiticLine& line : lines->lines) {
            if (line.pin == dspf::Pin::None || !dspf->holds_file_block(line.block)) continue;
            const dspf::RcWords words = lines->words(line);
            for (std::uint32_t n = 0; n < 2; ++n) {
                if (!nodes.has(words.nodes[n])) continue;
                pins.push_back({line.line, n, string(words.name),
                                line.letter == dspf::RcLetter::R, string(words.nodes[n])});
            }
        }
    }
    return true;
}

// The nodes of the physical net: those of its blocks (else the node asked),
// with the nodes that `.connect` joins to them
bool physical_nodes(NetQuestion& question, const InstanceView& view, const dspf::LogicalNet& net,
                    string_view asked, NameSet& nodes, QueryError& error) {
    if (net.dspf == nullptr) {
        nodes.add(asked);
    } else {
        if (!block_nodes(question, *net.dspf, net.block, nodes, error)) return false;
        for (std::uint32_t block : net.more_blocks) {
            if (!block_nodes(question, *net.dspf, block, nodes, error)) return false;
        }
    }
    const ConnectJoins& joins = view.nets().joins();
    if (joins.joined.empty()) return true;
    std::vector<string> kept;
    for (std::size_t k = 0; k < nodes.size(); ++k) {
        kept.push_back(view.nets().net_of(nodes.name(k)));
    }
    for (const auto& joined : joins.joined) {
        const string net_of = node_key(joined.second);
        if (std::find(kept.begin(), kept.end(), net_of) != kept.end()) nodes.add(joined.first);
    }
    for (const string& k : kept) {
        if (k != "0") nodes.add(k);
    }
    return true;
}

// With the close names of the nets, the ports and `close` (of the parasitic
// lines). Returns false.
bool no_such_net(const InstanceView& view, string_view asked, const std::vector<string>& close,
                 QueryError& error) {
    std::vector<string> shown;
    NameSet seen;
    auto add = [&](string_view name) {
        if (is_ground_name(name) || equals_ignore_case(name, asked) || seen.has(name)) return;
        seen.add(name);
        shown.emplace_back(name);
    };
    std::vector<string_view> written;
    for (const ElementLine* line : view.nets().elements()) {
        written.clear();
        view.nets().nodes(*line, written);
        for (string_view node : written) add(node);
    }
    for (string_view port : view.nets().ports()) add(port);
    for (const string& name : close) add(name);
    std::vector<NameChoice> names;
    for (const string& name : shown) names.push_back({name, name});
    return not_found(error, "net in " + ticked(def_name(view.instance().def)), asked,
                     closest_names(asked, names));
}

} // namespace

bool FoundNet::is_a_net() const {
    return !pins.empty() || !parasitic.empty() || only_parasitic || !ports.empty() ||
           is_global || is_ground || net.dspf != nullptr || !net.connected.empty();
}

bool find_net(NetQuestion& question, const InstanceView& view, string_view asked, NetView in_view,
              bool suggest, FoundNet& found, QueryError& error) {
    found = FoundNet{};
    found.asked_key = node_key(asked);
    const bool physical = in_view == NetView::Physical;
    const dspf::IncludedDspf* dspf = view.dspf();
    found.net = physical ? dspf::physical_net(dspf, view.nets().joins(), asked)
                         : view.logical_net(asked);
    found.pins = view.pins_on(found.net);
    NodeFacts facts;
    const bool in_block = found.net.dspf != nullptr;
    if (dspf != nullptr && found.pins.empty() && !(in_block && physical)) {
        if (!node_facts(question, view, asked, facts, error)) return false;
        if (!physical && !in_block && facts.has_block) {
            found.net = dspf::physical_net(dspf, view.nets().joins(),
                                           dspf->block(facts.block).net.name);
            found.pins = view.pins_on(found.net);
        }
    }
    if (physical && dspf != nullptr) {
        NameSet nodes;
        if (!physical_nodes(question, view, found.net, asked, nodes, error) ||
            !parasitic_pins(question, view, nodes, found.parasitic, error)) {
            return false;
        }
        std::stable_sort(found.parasitic.begin(), found.parasitic.end(),
                         [](const ParasiticPin& a, const ParasiticPin& b) {
                             return a.line < b.line;
                         });
    }
    found.spelled = facts.spelled;
    found.key = net_key(found.net);
    found.is_ground = found.key == "0";
    found.is_global = view.nets().is_global(found.key);
    found.ports = physical ? view.nets().ports_on(found.key) : view.ports_on(found.net);
    found.only_parasitic = found.pins.empty() && found.parasitic.empty() && facts.touched;
    if (found.is_a_net()) return true;
    return suggest && no_such_net(view, asked, facts.close, error);
}

string shown_name(const InstanceView& view, const FoundNet& found, string_view asked) {
    if (found.net.dspf != nullptr) return found.net.name;
    if (found.is_ground && found.asked_key == "0") return string(asked);
    if (found.key != found.asked_key) return found.net.name;
    string written = view.spelling(found.net, asked);
    if (!written.empty()) return written;
    return found.spelled.empty() ? string(asked) : found.spelled;
}

std::vector<string> unread_on(const InstanceView& view, const std::vector<LinePin>& pins) {
    std::vector<string> names;
    std::uint32_t last = UINT32_MAX;
    for (const LinePin& pin : pins) {
        // the pins of one element are next to each other
        const ElementLine& line = *view.nets().elements()[pin.element];
        if (pin.element == last || line.kind() != RecordKind::OtherElement) continue;
        last = pin.element;
        names.emplace_back(line.name());
    }
    return names;
}

namespace {

// The line that holds `at`
string_view line_at(string_view text, std::size_t at) {
    const std::size_t end = at == 0 ? string_view::npos : text.rfind('\n', at - 1);
    const string_view line = text.substr(end == string_view::npos ? 0 : end + 1);
    return line.substr(0, line.find_first_of("\r\n"));
}

// The non-warning diagnostics of `scope` before its first `.alter`, on lines
// that start with a letter: element lines that a load error skipped
void skipped_lines(const SourceFile& file, const Scope& scope, std::vector<string>& names) {
    const std::uint32_t alter =
        scope.alters.empty() ? UINT32_MAX : scope.alters.front().pos.line;
    for (const Diagnostic& d : scope.diagnostics) {
        if (!d.pos.is_set() || d.is_warning() || d.pos.line > alter) continue;
        const string_view line = line_at(file.text, d.pos.start);
        const string_view first = line.substr(0, line.find_first_of(" \t"));
        if (first.empty() || !is_ascii_letter(first.front())) continue;
        string name = ascii_lower(first);
        if (std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
    }
}

void files_of(const Level& level, std::vector<const SourceFile*>& files) {
    for (const SourceFile* file : level.files) {
        if (std::find(files.begin(), files.end(), file) == files.end()) files.push_back(file);
    }
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) files_of(branch.level, files);
    }
}

} // namespace

std::vector<string> skipped_in(const Session& session, const SubcktDef* def) {
    std::vector<string> names;
    if (def != nullptr) skipped_lines(*def->file, def->def->body, names);
    std::vector<const SourceFile*> files;
    files_of(def == nullptr ? session.netlist().top : def->body, files);
    for (const SourceFile* file : files) skipped_lines(*file, file->root, names);
    return names;
}

string skipped_caveat(std::size_t n) {
    return std::to_string(n) + " element line" + plural(n, "", "s") + " of this definition " +
           plural(n, "was", "were") + " skipped by a load error (`diagnostics`): " +
           plural(n, "its", "their") + " pins are not known, so " + plural(n, "it", "they") +
           " can touch this net";
}

// -------------------------------------------------------------- connect

bool connected_net(const InstanceView& view, const string& net, ConnectedNet& joined) {
    const NetInstance& at = view.instance();
    const PathLevel& level = at.path.back();
    const std::vector<const Item<Connect>*> statements =
        in_order(*level.level, *level.branches, &Level::connects, &BlockPlace::connects);
    const ConnectJoins& joins = view.nets().joins();
    std::vector<bool> ignored(statements.size(), false);
    for (const ConnectProblem& problem : joins.problems) {
        switch (problem.kind) {
        case ConnectProblem::Kind::SameNode:
        case ConnectProblem::Kind::Unused: ignored[problem.statement] = true; break;
        case ConnectProblem::Kind::GroundReplaced: joined.ground_replaced = net == "0"; break;
        default: break;
        }
    }
    joined.nodes.clear();
    joined.statements.clear();
    std::vector<string> keys;
    for (std::size_t k = 0; k < statements.size(); ++k) {
        if (ignored[k]) continue;
        const Item<Connect>& statement = *statements[k];
        bool on_net = false;
        for (Span name : {statement->node1, statement->node2}) {
            const string_view node = statement.text(name);
            if (view.nets().net_of(node) != net) continue;
            on_net = true;
            string key = node_key(node);
            if (std::find(keys.begin(), keys.end(), key) != keys.end()) continue;
            keys.push_back(std::move(key));
            joined.nodes.push_back(node);
        }
        if (on_net) joined.statements.push_back(statements[k]);
    }
    return !joined.statements.empty();
}

string loc_text(const Session& session, const SourceFile* file, std::uint32_t line) {
    const Loc loc = session.loc(file, line);
    return loc.file + ":" + std::to_string(loc.line);
}

string capped_list(const std::vector<string>& items, std::size_t max) {
    string text;
    for (std::size_t k = 0; k < items.size() && k < max; ++k) {
        if (k > 0) text += ", ";
        text += items[k];
    }
    if (items.size() > max) text += ", and " + std::to_string(items.size() - max) + " more";
    return text;
}

string statement_places(const Session& session,
                        const std::vector<const Item<Connect>*>& statements) {
    std::vector<string> places;
    for (const Item<Connect>* statement : statements) {
        places.push_back(loc_text(session, statement->file, (*statement)->node1.line));
    }
    return capped_list(places, kMaxListed);
}

std::vector<string> connect_alter_caveats(const Session& session, const InstanceView& view,
                                          const string& net, const string& asked) {
    std::vector<string> caveats;
    if (view.instance().def != nullptr) return caveats;
    const std::vector<Level>& alters = session.netlist().alters;
    for (std::size_t run = 0; run < alters.size(); ++run) {
        for (const Item<Connect>& c : alters[run].connects) {
            const string_view a = c.text(c->node1);
            const string_view b = c.text(c->node2);
            auto on_net = [&](string_view node) {
                return node_key(node) == asked || view.nets().net_of(node) == net;
            };
            if (!on_net(a) && !on_net(b)) continue;
            caveats.push_back("`.connect " + string(a) + " " + string(b) + "` of .alter #" +
                              std::to_string(run + 1) + " at " +
                              loc_text(session, c.file, c->node1.line) +
                              " joins these nodes in the later runs: this answer describes the "
                              "first run");
        }
    }
    return caveats;
}

string joined_blocks_caveat(const dspf::LogicalNet& net) {
    if (net.dspf == nullptr || net.more_blocks.empty()) return {};
    const string first = ticked(net.dspf->block(net.block).net.name);
    std::vector<string> others;
    for (const std::uint32_t block : net.more_blocks) {
        const dspf::DspfNet& other = net.dspf->block(block).net;
        others.push_back(ticked(other.name) + " (" + std::to_string(other.r.count) + " R, " +
                         std::to_string(other.c.count) + " C)");
    }
    string listed;
    for (const string& other : others) listed += ", " + other;
    return "`.connect` joins nodes of the DSPF nets " + first + listed +
           " (their `*|NET` blocks in " + ticked(net.dspf->file().file->path) +
           ") into this net: the answer lists the pins of all their nodes, and `parasitics` is "
           "the block of " +
           first + " only; the others have their own parasitics (not probed)";
}

// ------------------------------------------------------------------ text

void Capped::add(string text) {
    if (first_.empty()) {
        first_ = std::move(text);
    } else {
        ++more_;
    }
}

void Capped::add_to(std::vector<string>& caveats) const {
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

string pin_role(const ElementLine& line, std::size_t pin, std::size_t nodes,
                const SubcktDef* bound) {
    static constexpr const char* kMosfet[] = {"d", "g", "s", "b"};
    static constexpr const char* kBjt[] = {"c", "b", "e", "s"};
    static constexpr const char* kDiode[] = {"p", "n"};
    static constexpr const char* kTwoPins[] = {"1", "2"};
    switch (line.kind()) {
    case RecordKind::Mosfet:
        if (pin >= 4) return "e" + std::to_string(pin - 3);
        return kMosfet[pin];
    case RecordKind::Bjt: return kBjt[pin < 4 ? pin : 3];
    case RecordKind::Diode: return kDiode[pin < 2 ? pin : 1];
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor:
    case RecordKind::VoltageSource:
    case RecordKind::CurrentSource: return kTwoPins[pin < 2 ? pin : 1];
    case RecordKind::SubcktCall:
        if (bound != nullptr && bound->def->ports.size() == nodes) {
            return string(text_of(bound->file->text, bound->def->ports[pin]));
        }
        break;
    default: break;
    }
    return "n" + std::to_string(pin + 1);
}

const SubcktDef* binding(const InstancePath& path, const ElementLine& line) {
    return find_subckt(path, line.text(line.subckt_call().subckt));
}

} // namespace spice::query
