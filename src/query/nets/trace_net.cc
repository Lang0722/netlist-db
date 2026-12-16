#include "query/nets/trace_net.h"

#include <deque>
#include <unordered_set>

#include "query/connect_notes.h"
#include "query/nets/found_net.h"
#include "query/nets/net_info.h"
#include "query/other_runs.h"
#include "query/paths/caveats.h"
#include "query/paths/walk.h"
#include "query/show.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;

// The most steps of one trace
constexpr std::size_t kMaxHops = 100000;

// A net of an instance that the trace reached: the start net, then the
// net at the end of each step, in the order the steps were found. The
// trace goes on from each of them in that order, so the list is also the
// queue of the breadth-first search.
struct Reached {
    NetScope at;
    std::uint32_t key = 0;
    std::uint32_t depth = 0; // the number of steps from the start net
    // The step that reached it (not for the start net): from the net
    // `from` of the list, up to the parent or down into an instance
    std::uint32_t from = 0;
    bool up = false;
    // The name of the net as the step reaches it: of the port or the pin
    // (a name of the deck); for the start net, the name of its answer
    std::string_view name;
    // Ground or a `.global` name: the trace does not go on from it
    bool every_level = false;
    // As `Hop::connectivity_incomplete`
    bool incomplete = false;
};

// A step found from a net of the trace, before it is known whether its
// net was reached already
struct Next {
    NetScope to;
    std::uint32_t key = 0;
    bool up = false;
    std::string_view name;
};

// The nets of a list of `Reached` by (instance path, definition, net
// key), for a set of their indexes: each such net is reached once.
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

// "`x` has 3 nodes, but subckt `cell` has 2 ports: ...": the X line that
// makes the instance `path` of `def` binds no port
string port_count_note(const Database& db, const string& path, std::size_t nodes, DefId def) {
    return ticked(path) + " has " + std::to_string(nodes) + " nodes, but subckt `" +
           def_name(db, def) + "` has " + std::to_string(db.def(def).ports.size()) +
           " ports: HSPICE rejects the deck (diagnostic `port_count_mismatch`); the trace stops "
           "there";
}

// One breadth-first trace
class Trace {
  public:
    // A trace of at most `depth` steps from the net `key`, named `name`,
    // of the scope at the end of `chain`. `name` and `chain` are read
    // until the trace is finished.
    Trace(const Database& db, const std::vector<ChainLevel>& chain, std::uint32_t key,
          std::string_view name, TraceDir direction, std::uint32_t depth);

    // Finds the steps, the nearest first, until there is no net to go on
    // from or the trace has `kMaxHops` steps
    void run();
    // Sets the steps of `answer` to the page `page` of the steps found,
    // and adds the caveats of where the trace stopped to its caveats
    bool finish(const Page& page, NetTrace& answer, QueryError& error);

  private:
    bool note(const Reached& net);
    bool add(Next next, std::uint32_t from);
    void down_hops(const Reached& step, std::vector<Next>& next);
    void up_hops(const Reached& step, std::vector<Next>& next);
    Hop hop(const Reached& end) const;

    const Database& db_;
    // The chain of the start scope: the trace goes up along it
    const std::vector<ChainLevel>& chain_;
    bool down_;
    bool up_;
    std::uint32_t depth_; // the most steps from the start
    // A path with no call cycle holds each definition at most once, so it
    // goes at most this far up and then down. Only a call cycle (which
    // HSPICE rejects, diagnostic `subckt_cycle`) goes further, with a
    // longer path at each step: the cap bounds the memory.
    std::uint32_t cap_;
    // The start net, then the net at the end of each step. A deque: a
    // trace of many steps does not copy the list as it grows.
    std::deque<Reached> reached_;
    // The indexes of `reached_`, to find a net that was reached before
    std::unordered_set<std::uint32_t, NetHash, SameNet> seen_;
    // The full names of the elements of types with no reader, and of the
    // element lines that a load error skipped, on the nets of the trace
    std::vector<string> incomplete_;
    bool full_ = false; // it stopped at `kMaxHops` steps
    bool cut_ = false;  // it stopped at `cap_` steps from the start
    // The caveats of the places where the trace stops, one of each kind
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

// Records what the net `net` adds to the answer of the trace: the
// elements that can touch it beyond those listed (true when there is
// one), and the notes of its `.connect` statements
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

// Adds the net at the end of the step `next` from the net `from` of the
// list, unless it was reached before. False when the trace is full.
bool Trace::add(Next next, std::uint32_t from) {
    Reached net;
    net.at = std::move(next.to);
    net.key = next.key;
    net.depth = reached_[from].depth + 1;
    net.from = from;
    net.up = next.up;
    net.name = next.name;
    net.every_level = net.key == kGroundKey || is_global_key(db_, net.key);
    // the set finds a net by its place in the list: it goes there first
    const auto index = static_cast<std::uint32_t>(reached_.size());
    reached_.push_back(std::move(net));
    const bool is_new = seen_.count(index) == 0;
    const bool full = index > kMaxHops; // the list has the start net too
    if (!is_new || full) {
        reached_.pop_back();
        return !is_new;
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

// The steps down from the net `step`: into the instance that each X line
// with a pin on it makes, to the port of that pin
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
        // With `.` in instance names, the joined path can be the full
        // name of an instance that HSPICE creates first: then it names
        // that one, not this one.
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

// The steps up from the net `step`, when its instance is on the chain of
// the start scope: from each port on the net to the net of the parent on
// that pin of the X line
void Trace::up_hops(const Reached& step, std::vector<Next>& next) {
    const NetScope& from = step.at;
    if (!from.on_chain || from.level == 0) return;
    const ElemAt x = chain_[from.level].x;
    const NetScope& parent = chain_[from.level - 1].at;
    const View<Sym> pins = db_.def(x.holder).pins_of(db_.def(x.holder).elements[x.elem]);
    const std::vector<std::size_t> on_net =
        dspf::ports_on_net(db_, DefNets(db_, from.def()), NetView::Logical, step.key);
    if (on_net.empty()) return;
    // as down: an X line whose node count is not the port count binds no
    // port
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

// The step that reached the net `end`, as the answer gives it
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
    // the step `k` reached the net `k + 1` of the list: the start is first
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
    // the start net must be a net of the scope; it can be a full node name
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

} // namespace spice::query
