// The instances, nets and pins that the net answers read.
#include "query/nets.h"

#include <algorithm>
#include <utility>

#include "hier/instance.h"
#include "query/other_runs.h"
#include "query/paths.h"
#include "query/show.h"
#include "text/chars.h"
#include "text/close_names.h"
#include "text/name_set.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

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

} // namespace

// ------------------------------------------------------------- question

NetQuestion::NetQuestion(const Session& session)
    : session_(session),
      globals_(global_keys(session.netlist().top, session.top().active)),
      selector_(session.netlist().top, session.top().active.branches) {}

bool NetQuestion::find_path(string_view path, FoundPath& found, PathError& error) {
    const bool ok = session_.with_readers([&](Readers& readers) {
        return readers.paths.find(session_.root(), path, PathWant::Instance, found, error);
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
        dspf_unread(error, dspf.file().file->path, why);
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
    const string_view asked = trim(scope_path);
    const Session& session = question.session();
    if (!has_root(session, asked, PathWant::Instance, error)) return false;
    FoundPath& found = chain.found;
    PathError failed;
    const string path = ascii_lower(asked);
    if (!question.find_path(asked, found, failed)) {
        if (failed.kind == PathError::Kind::NotFollowed) {
            return bad_argument(error, not_followed(line_path(path, failed.at, *failed.line),
                                                    *failed.line, failed.error, nullptr,
                                                    "the path cannot go on below it"));
        }
        return session.with_dspf(
            [&](dspf::DspfFiles& files) { return path_error(files, failed, asked, error); });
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
        chain.caveats = reading_caveats(found, asked);
    }
    session.with_readers(
        [&](Readers& readers) { append(chain.caveats, line_caveats(found, readers)); });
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
    if (view.instance().def != nullptr) return {};
    return connect_alter_caveats(session, [&](string_view node) {
        return node_key(node) == asked || view.nets().net_of(node) == net;
    });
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

const SubcktDef* binding(const InstancePath& path, const ElementLine& line) {
    return find_subckt(path, line.text(line.subckt_call().subckt));
}

} // namespace spice::query
