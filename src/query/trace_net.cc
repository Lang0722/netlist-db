// The answer of `trace_net`: a breadth-first walk over the ports of the
// instances that a net reaches.
#include "query/trace_net.h"

#include <deque>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "hier/instance.h"
#include "hier/roots.h"
#include "query/net_info.h"
#include "query/nets.h"
#include "query/show.h"
#include "query/written.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

constexpr std::size_t kMaxHops = 100000;

// An instance that the trace reads
struct TraceInstance {
    NetInstance at;
    std::size_t parent = 0; // in the list; the root is its own parent
    bool on_chain = false;  // on the path asked: a trace goes up only from such an instance
    std::size_t level = 0;  // on the path asked; 0 for the root
};

// A net that the trace reached. The list of them, in the order found, is
// also the queue of the breadth-first search.
struct Reached {
    std::size_t instance = 0;
    string key;
    std::uint32_t depth = 0; // steps from the start net
    // The step that reached it (not for the start net), from `from` in the list
    std::uint32_t from = 0;
    bool up = false;
    string name;              // as its level writes it; for the start net, its answer name
    bool every_level = false; // ground or `.global`: the trace stops there
    bool incomplete = false;  // as `Hop::connectivity_incomplete`
    std::vector<std::pair<const ElementLine*, std::uint32_t>> x_pins; // X lines with a pin on it
    std::vector<std::size_t> ports; // the ports on it
};

// Any instance name with a `.`: a path can then name another instance
bool has_dotted_instances(const Netlist& netlist) {
    auto dotted = [](const Level& level) {
        bool found = false;
        auto check = [&](const ElementLine& line, bool) {
            if (line.kind() == RecordKind::SubcktCall &&
                line.name().find('.') != string_view::npos) {
                found = true;
            }
        };
        for_each_written(level, &Level::elements, &BlockPlace::elements, check);
        return found;
    };
    if (dotted(netlist.top)) return true;
    for (const SubcktDef* def : all_definitions(netlist)) {
        if (dotted(def->body)) return true;
    }
    return false;
}

class Trace {
  public:
    // From the net `key` of the scope at the end of `chain`, named `name`
    Trace(NetQuestion& question, NetChain& chain, const string& key, const string& name,
          TraceDir direction, std::uint32_t depth);

    // Nearest first, up to `kMaxHops` steps
    void run();
    // Pages the steps, and adds the caveats of where the trace stopped
    bool finish(const Page& page, NetTrace& answer, QueryError& error);

  private:
    struct Next {
        std::size_t instance = 0;
        string_view node; // the port, or the node of the X line, as written
        bool up = false;
    };

    void note(Reached& net, const InstanceView& view, const dspf::LogicalNet& logical);
    bool add(const Next& next, std::uint32_t from);
    void down_hops(const Reached& step, std::vector<Next>& next);
    void up_hops(const Reached& step, std::vector<Next>& next);
    std::size_t child(std::size_t above, const ElementLine& line, const SubcktDef& def);
    bool same_instance(const TraceInstance& made);
    Hop hop(const Reached& end) const;

    NetQuestion& question_;
    std::deque<TraceInstance> instances_; // a deque: growing moves nothing
    std::map<std::pair<std::size_t, const ElementLine*>, std::size_t> children_;
    bool down_;
    bool up_;
    std::uint32_t depth_;
    bool dotted_;
    std::deque<Reached> reached_;
    std::set<std::pair<std::size_t, string>> seen_; // (instance, key)
    // Full names of elements with no reader and of lines a load error skipped
    std::vector<string> incomplete_;
    bool full_ = false; // it stopped at `kMaxHops` steps
    // Where the trace stops, one caveat of each kind
    Capped unbound_{"`X` line"};  // an X line with no visible definition
    Capped mismatch_{"`X` line"}; // an X line whose node count is not the port count
    Capped cycle_{"`X` line"};    // an X line that the walk does not go below
    Capped stopped_{"net"};       // ground or a `.global` net reached
    Capped renamed_{"step"};      // a step whose instance path names another instance
    Capped joined_{"net"};        // a net that `.connect` statements join
    Capped joined_alter_{"net"};  // a `.connect` statement of an `.alter` run on a net
};

Trace::Trace(NetQuestion& question, NetChain& chain, const string& key, const string& name,
             TraceDir direction, std::uint32_t depth)
    : question_(question), down_(direction != TraceDir::Up), up_(direction != TraceDir::Down),
      depth_(depth), dotted_(down_ && has_dotted_instances(question.session().netlist())) {
    for (std::size_t k = 0; k < chain.levels.size(); ++k) {
        TraceInstance level;
        level.at = std::move(chain.levels[k]);
        level.parent = k == 0 ? 0 : k - 1;
        level.on_chain = true;
        level.level = k;
        if (k > 0) children_.emplace(std::make_pair(k - 1, level.at.line), k);
        instances_.push_back(std::move(level));
    }
    chain.levels.clear();
    Reached start;
    start.instance = instances_.size() - 1;
    const InstanceView view(question_, instances_.back().at);
    const dspf::LogicalNet logical = view.logical_net(key);
    start.key = key;
    start.name = name;
    start.every_level = key == "0" || view.nets().is_global(key);
    note(start, view, logical);
    seen_.emplace(start.instance, start.key);
    reached_.push_back(std::move(start));
}

// Records the elements that can touch `net` beyond those listed (`net.incomplete`),
// the notes of its `.connect` statements, and where it goes on
void Trace::note(Reached& net, const InstanceView& view, const dspf::LogicalNet& logical) {
    const TraceInstance& at = instances_[net.instance];
    const string& path = at.at.name;
    auto full = [&](const string& name) { return path.empty() ? name : path + "." + name; };
    const std::size_t before = incomplete_.size();
    const std::vector<LinePin> pins = view.pins_on(logical);
    for (const string& element : unread_on(view, pins)) {
        incomplete_.push_back(full(ascii_lower(element)));
    }
    for (const string& line : skipped_in(question_.session(), at.at.def)) {
        incomplete_.push_back(full(line));
    }
    net.incomplete = incomplete_.size() > before;
    for (const LinePin& pin : pins) {
        const ElementLine* line = view.nets().elements()[pin.element];
        if (line->kind() == RecordKind::SubcktCall) net.x_pins.emplace_back(line, pin.pin);
    }
    if (at.on_chain && at.level > 0) net.ports = view.ports_on(logical);
    for (const string& joined : logical.connected) {
        ConnectedNet connected;
        if (!connected_net(view, joined, connected)) continue;
        std::vector<string> nodes;
        for (string_view node : connected.nodes) nodes.emplace_back(node);
        joined_.add(ticked(net.name) + " in " + ticked(path) + " joins the nodes " +
                    capped_list(nodes, kMaxListed) +
                    " by `.connect`: HSPICE evaluates them as one node (" + kConnectRule +
                    "), so the trace goes on from all of them");
    }
    for (string& caveat : connect_alter_caveats(question_.session(), view, net.key, net.key)) {
        joined_alter_.add(std::move(caveat));
    }
}

void Trace::run() {
    std::vector<Next> next;
    for (std::uint32_t at = 0; at < reached_.size(); ++at) {
        const Reached& step = reached_[at];
        if (step.every_level || step.depth >= depth_) continue;
        next.clear();
        if (down_) down_hops(step, next);
        if (up_) up_hops(step, next);
        for (const Next& found : next) {
            if (!add(found, at)) {
                full_ = true;
                return;
            }
        }
    }
}

// Unless the net was reached before. False when the trace is full.
bool Trace::add(const Next& next, std::uint32_t from) {
    const InstanceView view(question_, instances_[next.instance].at);
    const dspf::LogicalNet logical = view.logical_net(next.node);
    string key = net_key(logical);
    if (!seen_.emplace(next.instance, key).second) return true;
    if (reached_.size() > kMaxHops) return false; // the list holds the start net too
    Reached net;
    net.instance = next.instance;
    net.key = std::move(key);
    net.depth = reached_[from].depth + 1;
    net.from = from;
    net.up = next.up;
    net.name = view.spelling(logical, next.node);
    net.every_level = net.key == "0" || view.nets().is_global(net.key);
    note(net, view, logical);
    if (net.every_level) {
        stopped_.add(ticked(net.name) + " in " + ticked(instances_[net.instance].at.name) +
                     " is " + (net.key == "0" ? "ground" : "a `.global` net") +
                     ": one net at every level by its name, so the trace does not follow it "
                     "further");
    }
    reached_.push_back(std::move(net));
    return true;
}

std::size_t Trace::child(std::size_t above, const ElementLine& line, const SubcktDef& def) {
    const auto known = children_.find({above, &line});
    if (known != children_.end()) return known->second;
    TraceInstance made;
    made.at = question_.child(instances_[above].at, line, def);
    made.parent = above;
    instances_.push_back(std::move(made));
    children_.emplace(std::make_pair(above, &line), instances_.size() - 1);
    return instances_.size() - 1;
}

// Whether the path of `made` names it: with `.` in instance names, it can
// name another instance, which HSPICE creates first
bool Trace::same_instance(const TraceInstance& made) {
    FoundPath found;
    PathError error;
    return question_.find_path(made.at.name, found, error) && found.element == made.at.line &&
           found.makes_instance && found.binds_to == made.at.def;
}

// Into the instance of each X line with a pin on the net, to that port
void Trace::down_hops(const Reached& step, std::vector<Next>& next) {
    const std::size_t from = step.instance;
    for (const auto& pin : step.x_pins) {
        const ElementLine& x = *pin.first;
        const NetInstance& above = instances_[from].at;
        const string name = ascii_lower(x.name());
        const string path = above.name.empty() ? name : above.name + "." + name;
        const SubcktDef* def = binding(above.path, x);
        std::vector<const SubcktDef*> expanding;
        for (std::size_t k = from;; k = instances_[k].parent) {
            const SubcktDef* in = instances_[k].at.def;
            if (in != nullptr) expanding.insert(expanding.begin(), in);
            if (instances_[k].parent == k) break;
        }
        SelectError why;
        if (!can_follow(x.subckt_call(), def, expanding, why)) {
            switch (why.kind) {
            case SelectError::Kind::NodeCount:
                mismatch_.add(ticked(path) + " has " + std::to_string(why.count) +
                              " nodes, but subckt " + ticked(def_name(def)) + " has " +
                              std::to_string(why.ports) +
                              " ports: HSPICE rejects the deck (diagnostic `port_count_mismatch`); "
                              "the trace stops there");
                break;
            case SelectError::Kind::Recursive:
            case SelectError::Kind::TooDeep:
                cycle_.add(ticked(path) + " calls subckt " + ticked(def_name(def)) +
                           (why.kind == SelectError::Kind::Recursive
                                ? ", inside an instance of it (diagnostic `subckt_cycle`, which "
                                  "HSPICE rejects)"
                                : " below " + std::to_string(kMaxHierarchyDepth) +
                                      " levels of instances (diagnostic `hierarchy_too_deep`)") +
                           ": the walk does not go below it, so the trace stops there");
                break;
            default:
                unbound_.add(ticked(path) + " calls subckt " +
                             ticked(x.text(x.subckt_call().subckt)) +
                             ", which has no visible definition on this path (diagnostic "
                             "`unresolved_subckt`): the trace stops there");
                break;
            }
            continue;
        }
        const std::size_t below = child(from, x, *def);
        if (dotted_ && !same_instance(instances_[below])) {
            renamed_.add(ticked(path) +
                         " is the full name of another instance, which HSPICE creates first: "
                         "HSPICE lists the instance of this step (" +
                         ticked(name) + " in " + ticked(def_name(above.def)) +
                         ") as circuit `.` (golden `hier_dotted_collision`), so a query with this "
                         "path answers for the other instance");
        }
        Next found;
        found.instance = below;
        found.node = text_of(def->file->text, def->def->ports[pin.second]);
        next.push_back(found);
    }
}

// Only from an instance on the path asked: from each port on the net to the
// parent's net on that pin
void Trace::up_hops(const Reached& step, std::vector<Next>& next) {
    const TraceInstance& from = instances_[step.instance];
    if (!from.on_chain || from.level == 0) return;
    const ElementLine& x = *from.at.line;
    for (const std::size_t port : step.ports) {
        Next found;
        found.instance = from.parent;
        found.node = x.text(x.subckt_call().nodes[port]);
        found.up = true;
        next.push_back(found);
    }
}

Hop Trace::hop(const Reached& end) const {
    const Reached& start = reached_[end.from];
    Hop hop;
    hop.from_scope = instances_[start.instance].at.name;
    hop.from_net = start.name;
    hop.via_instance = end.up ? hop.from_scope : instances_[end.instance].at.name;
    hop.to_scope = instances_[end.instance].at.name;
    hop.to_net = end.name;
    hop.up = end.up;
    hop.depth = end.depth;
    hop.connectivity_incomplete = end.incomplete;
    return hop;
}

bool Trace::finish(const Page& page, NetTrace& answer, QueryError& error) {
    PageRange range;
    if (!page_range(reached_.size() - 1, page, range, error)) return false;
    answer.hops = paged<Hop>(range, page);
    // step `k` reached net `k + 1`: the start net is first
    for (std::size_t k = range.first; k < range.last; ++k) {
        answer.hops.items.push_back(hop(reached_[k + 1]));
    }
    answer.truncated = full_;
    answer.connectivity_incomplete = !incomplete_.empty();
    answer.incomplete_due_to = std::move(incomplete_);

    std::vector<string>& caveats = answer.caveats;
    for (const Capped* stop : {&unbound_, &mismatch_, &cycle_, &stopped_, &renamed_}) {
        stop->add_to(caveats);
    }
    if (full_) {
        caveats.push_back("the trace stopped at " + std::to_string(kMaxHops) +
                          " steps before depth " + std::to_string(depth_) +
                          ": trace from a deeper scope or with a smaller depth");
    }
    for (const Capped* note : {&joined_, &joined_alter_}) note->add_to(caveats);
    return true;
}

} // namespace

bool trace_net(const Session& session, string_view scope_path, string_view net,
               TraceDir direction, std::uint32_t depth, const Page& page, NetTrace& answer,
               QueryError& error) {
    NetQuestion question(session);
    // the start net can be a full node name
    NetAnswer start;
    Page no_pins;
    no_pins.limit = 0;
    if (!net_by_full_name(question, scope_path, net, NetView::Logical, no_pins, start, error)) {
        return false;
    }
    answer = NetTrace{};
    answer.scope = start.info.scope;
    answer.net = start.info.net;
    answer.caveats = std::move(start.notes);
    for (const string& caveat : start.chain.caveats) answer.caveats.push_back(caveat);
    if (start.info.is_ground || start.info.is_global) {
        answer.caveats.push_back(ticked(answer.net) + " is " +
                                 (start.info.is_ground ? "ground" : "a `.global` net") +
                                 ": it is one net at every level by its name, so the trace does "
                                 "not follow it through ports");
    }
    Trace trace(question, start.chain, start.key, answer.net, direction, depth);
    trace.run();
    return trace.finish(page, answer, error);
}

} // namespace spice::query
