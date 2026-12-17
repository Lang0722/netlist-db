#include "query/old/nets/trace_net.h"

#include <deque>
#include <unordered_set>

#include "query/old/connect_notes.h"
#include "query/old/nets/found_net.h"
#include "query/old/nets/net_info.h"
#include "query/old/other_runs.h"
#include "query/old/paths/caveats.h"
#include "query/old/paths/walk.h"
#include "query/old/show.h"
#include "text/chars.h"

namespace spice::query::old {

namespace {

using std::string;

constexpr std::size_t kMaxHops = 100000;

// A net that the trace reached. The list of them, in the order found, is
// also the queue of the breadth-first search.
struct Reached {
    NetScope at;
    std::uint32_t key = 0;
    std::uint32_t depth = 0; // steps from the start net
    // The step that reached it (not for the start net), from `from` in the list
    std::uint32_t from = 0;
    bool up = false;
    // The port or pin name of the deck; for the start net, its answer name
    std::string_view name;
    bool every_level = false; // ground or `.global`: the trace stops there
    bool incomplete = false;  // as `Hop::connectivity_incomplete`
};

// A step before it is known whether its net was reached already
struct Next {
    NetScope to;
    std::uint32_t key = 0;
    bool up = false;
    std::string_view name;
};

// A set of indexes of `Reached` by (instance path, definition, net key):
// each net is reached once
struct SameNet {
    const std::deque<Reached>* list;

    bool operator()(std::uint32_t a, std::uint32_t b) const {
        const Reached& x = (*list)[a];
        const Reached& y = (*list)[b];
        return x.key == y.key && x.at.def() == y.at.def() && x.at.path == y.at.path;
    }
};

struct NetHash {
    const std::deque<Reached>* list;

    std::size_t operator()(std::uint32_t index) const {
        const Reached& net = (*list)[index];
        const std::uint64_t in_def = (std::uint64_t{net.at.def().index} << 32) | net.key;
        return std::hash<string>()(net.at.path) ^ std::hash<std::uint64_t>()(in_def);
    }
};

string joined_path(const string& above, const string& name) {
    return above.empty() ? name : above + "." + name;
}

// "`x` has 3 nodes, but subckt `cell` has 2 ports: ..."
string port_count_note(const Database& db, const string& path, std::size_t nodes, DefId def) {
    return ticked(path) + " has " + std::to_string(nodes) + " nodes, but subckt `" +
           def_name(db, def) + "` has " + std::to_string(db.def(def).ports.size()) +
           " ports: HSPICE rejects the deck (diagnostic `port_count_mismatch`); the trace stops "
           "there";
}

class Trace {
  public:
    // From the net `key` of the scope at the end of `chain`. `name` and
    // `chain` must outlive the trace.
    Trace(const Database& db, const std::vector<ChainLevel>& chain, std::uint32_t key,
          std::string_view name, TraceDir direction, std::uint32_t depth);

    // Nearest first, up to `kMaxHops` steps
    void run();
    // Pages the steps, and adds the caveats of where the trace stopped
    bool finish(const Page& page, NetTrace& answer, QueryError& error);

  private:
    bool note(const Reached& net);
    bool add(Next next, std::uint32_t from);
    void down_hops(const Reached& step, std::vector<Next>& next);
    void up_hops(const Reached& step, std::vector<Next>& next);
    Hop hop(const Reached& end) const;

    const Database& db_;
    const std::vector<ChainLevel>& chain_;
    bool down_;
    bool up_;
    std::uint32_t depth_;
    // A path with no call cycle holds each definition at most once, so it
    // goes at most this far up and then down. Only a call cycle (rejected,
    // `subckt_cycle`) goes further: the cap bounds the memory.
    std::uint32_t cap_;
    std::deque<Reached> reached_; // a deque: growing copies nothing
    std::unordered_set<std::uint32_t, NetHash, SameNet> seen_; // indexes of `reached_`
    // Full names of elements with no reader and of lines a load error skipped
    std::vector<string> incomplete_;
    bool full_ = false; // it stopped at `kMaxHops` steps
    bool cut_ = false;  // it stopped at `cap_` steps from the start
    // Where the trace stops, one caveat of each kind
    Capped unbound_{"`X` line"};  // an X line with no visible definition
    Capped mismatch_{"`X` line"}; // an X line whose node count is not the port count
    Capped stopped_{"net"};       // ground or a `.global` name reached
    Capped renamed_{"step"};      // a step whose instance path names another instance
    Capped joined_{"net"};        // a net that `.connect` statements join
    Capped joined_if_{"net"};     // a statement of such a net in an `.if` branch
    Capped joined_alter_{"net"};  // a `.connect` statement of an `.alter` block on a net
};

Trace::Trace(const Database& db, const std::vector<ChainLevel>& chain, std::uint32_t key,
             std::string_view name, TraceDir direction, std::uint32_t depth)
    : db_(db), chain_(chain), down_(direction != TraceDir::Up), up_(direction != TraceDir::Down),
      depth_(depth), cap_(static_cast<std::uint32_t>(2 * db.defs.size() + 2)),
      seen_(16, NetHash{&reached_}, SameNet{&reached_}) {
    Reached start;
    start.at = chain.back().at;
    start.key = key;
    start.name = name;
    start.every_level = key == kGroundKey || is_global_key(db, key);
    note(start);
    reached_.push_back(std::move(start));
    seen_.insert(0);
}

// Records the elements that can touch `net` beyond those listed (true when
// there is one), and the notes of its `.connect` statements
bool Trace::note(const Reached& net) {
    const NetScope& at = net.at;
    const DefNets nets(db_, at.def());
    const std::size_t before = incomplete_.size();
    const NetPins pins = logical_pins(db_, nets, net.key);
    for (const string& element : unparsed_on(db_, at.def(), pins.view())) {
        incomplete_.push_back(joined_path(at.path, ascii_lower(element)));
    }
    for (const SkippedLine& line : skipped_in(db_, at.def())) {
        incomplete_.push_back(joined_path(at.path, line.name));
    }
    if (!db_.def(at.def()).connects.empty()) {
        for (const std::uint32_t key : dspf::logical_net(db_, nets, net.key).connected) {
            const ConnectedNet* joined = nets.connected(key);
            if (joined == nullptr) continue;
            joined_.add(connect_trace_note(db_, *joined, net.name, at.path));
            string in_if = connect_if_caveat(db_, at.def(), *joined);
            if (!in_if.empty()) joined_if_.add(std::move(in_if));
        }
        for (string& caveat : connect_alter_caveats(db_, nets, net.key, net.key)) {
            joined_alter_.add(std::move(caveat));
        }
    }
    return incomplete_.size() > before;
}

void Trace::run() {
    std::vector<Next> next;
    for (std::uint32_t at = 0; at < reached_.size(); ++at) {
        const Reached& step = reached_[at];
        if (step.every_level || step.depth >= depth_) continue;
        if (step.depth >= cap_) {
            cut_ = true;
            continue;
        }
        next.clear();
        if (down_) down_hops(step, next);
        if (up_) up_hops(step, next);
        for (Next& found : next) {
            if (!add(std::move(found), at)) {
                full_ = true;
                return;
            }
        }
    }
}

// Unless the net was reached before. False when the trace is full.
bool Trace::add(Next next, std::uint32_t from) {
    Reached net;
    net.at = std::move(next.to);
    net.key = next.key;
    net.depth = reached_[from].depth + 1;
    net.from = from;
    net.up = next.up;
    net.name = next.name;
    net.every_level = net.key == kGroundKey || is_global_key(db_, net.key);
    // the set finds a net by its index in the list: push it there first
    const auto index = static_cast<std::uint32_t>(reached_.size());
    reached_.push_back(std::move(net));
    if (seen_.count(index) != 0) {
        reached_.pop_back();
        return true;
    }
    if (index > kMaxHops) { // the list holds the start net too
        reached_.pop_back();
        return false;
    }
    seen_.insert(index);
    Reached& added = reached_.back();
    added.incomplete = note(added);
    if (added.every_level) {
        stopped_.add(ticked(added.name) + " in " + ticked(added.at.path) + " is " +
                     (added.key == kGroundKey ? "ground" : "a `.global` net") +
                     ": one net at every level by its name, so the trace does not follow it "
                     "further");
    }
    return true;
}

// Into the instance of each X line with a pin on the net, to that port
void Trace::down_hops(const Reached& step, std::vector<Next>& next) {
    const NetScope& from = step.at;
    const Def& def = db_.def(from.def());
    const NetPins pins = logical_pins(db_, DefNets(db_, from.def()), step.key);
    for (const NetPin& pin : pins.view()) {
        const Element& x = def.elements[pin.elem];
        if (x.kind != ElemKind::Instance) continue;
        const string name = ascii_lower(db_.name(x.name));
        string path = joined_path(from.path, name);
        const DefId target = x.callee != kNoSym
                                 ? bind_in(db_, from.scope.def, from.scope.context, x.callee)
                                 : kNoDef;
        if (target == kNoDef) {
            const std::string_view callee = x.callee != kNoSym ? db_.name(x.callee) : "";
            unbound_.add(ticked(path) + " calls subckt " + ticked(callee) +
                         ", which has no visible definition on this path (diagnostic "
                         "`unresolved_subckt`): the trace stops there");
            continue;
        }
        const std::vector<Sym>& ports = db_.def(target).ports;
        const std::size_t nodes = def.pins_of(x).size();
        if (ports.size() != nodes) {
            mismatch_.add(port_count_note(db_, path, nodes, target));
            continue;
        }
        // With `.` in instance names, the path can name another instance
        // that HSPICE creates first
        if (has_dotted_instances(db_)) {
            Walk walked;
            QueryError error;
            const bool same = walk(db_, path, Want::Instance, walked, error) &&
                              walked.element() == ElemAt{from.def(), pin.elem} &&
                              walked.binding() == target;
            if (!same) {
                renamed_.add(ticked(path) +
                             " is the full name of another instance, which HSPICE creates "
                             "first: HSPICE lists the instance of this step (" +
                             ticked(name) + " in `" + def_name(db_, from.def()) +
                             "`) as circuit `.` (golden `hier_dotted_collision`), so a query "
                             "with this path answers for the other instance");
            }
        }
        const Sym port = ports[pin.pin];
        const DefNets below(db_, target);
        Next found;
        found.to = NetScope{child_scope(db_, from.scope, target), std::move(path), false, 0};
        found.key = dspf::logical_net(db_, below, net_key(db_, port)).key;
        found.name = below.name_for(found.key, port);
        next.push_back(std::move(found));
    }
}

// Only from an instance on the start chain: from each port on the net to
// the parent's net on that pin
void Trace::up_hops(const Reached& step, std::vector<Next>& next) {
    const NetScope& from = step.at;
    if (!from.on_chain || from.level == 0) return;
    const ElemAt x = chain_[from.level].x;
    const NetScope& parent = chain_[from.level - 1].at;
    const View<Sym> pins = db_.def(x.holder).pins_of(db_.def(x.holder).elements[x.elem]);
    const std::vector<std::size_t> on_net =
        dspf::ports_on_net(db_, DefNets(db_, from.def()), NetView::Logical, step.key);
    if (on_net.empty()) return;
    // as down: an X line whose node count is not the port count binds no port
    if (pins.size() != db_.def(from.def()).ports.size()) {
        mismatch_.add(port_count_note(db_, from.path, pins.size(), from.def()));
        return;
    }
    const DefNets above(db_, parent.def());
    for (std::size_t port : on_net) {
        const Sym node = pins[port];
        Next found;
        found.to = parent;
        found.key = dspf::logical_net(db_, above, net_key(db_, node)).key;
        found.up = true;
        found.name = above.name_for(found.key, node);
        next.push_back(std::move(found));
    }
}

Hop Trace::hop(const Reached& end) const {
    const Reached& start = reached_[end.from];
    Hop hop;
    hop.from_scope = start.at.path;
    hop.from_net = string(DefNets(db_, start.at.def()).name(start.key));
    hop.via_instance = end.up ? start.at.path : end.at.path;
    hop.to_scope = end.at.path;
    hop.to_net = string(end.name);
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
    answer.truncated = full_ || cut_;
    answer.connectivity_incomplete = !incomplete_.empty();
    answer.incomplete_due_to = std::move(incomplete_);

    std::vector<string>& caveats = answer.caveats;
    for (const Capped* stop : {&unbound_, &mismatch_, &stopped_, &renamed_}) stop->add_to(caveats);
    if (full_) {
        caveats.push_back("the trace stopped at " + std::to_string(kMaxHops) +
                          " steps before depth " + std::to_string(depth_) +
                          ": trace from a deeper scope or with a smaller depth");
    }
    if (cut_) {
        caveats.push_back("the trace stopped at depth " + std::to_string(cap_) +
                          ": only a call cycle (diagnostic `subckt_cycle`, which HSPICE "
                          "rejects) goes deeper");
    }
    for (const Capped* note : {&joined_, &joined_if_, &joined_alter_}) note->add_to(caveats);
    return true;
}

} // namespace

bool trace_net(const Database& db, std::string_view scope_path, std::string_view net,
               TraceDir direction, std::uint32_t depth, const Page& page, NetTrace& answer,
               QueryError& error) {
    // the start net can be a full node name
    NetAnswer start;
    std::vector<string> notes;
    Page no_pins;
    no_pins.limit = 0;
    if (!net_by_full_name(db, scope_path, net, NetView::Logical, no_pins, start, notes, error)) {
        return false;
    }
    answer = NetTrace{};
    answer.scope = start.info.scope;
    answer.net = start.info.net;
    answer.caveats = std::move(notes);
    for (const string& caveat : start.chain.caveats) answer.caveats.push_back(caveat);

    Trace trace(db, start.chain.levels, start.key, answer.net, direction, depth);
    const bool ground = start.key == kGroundKey;
    if (ground || is_global_key(db, start.key)) {
        answer.caveats.push_back(ticked(answer.net) + " is " +
                                 (ground ? "ground" : "a `.global` net") +
                                 ": it is one net at every level by its name, so the trace does "
                                 "not follow it through ports");
    }
    trace.run();
    return trace.finish(page, answer, error);
}

} // namespace spice::query::old
