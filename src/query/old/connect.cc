// Joins the nodes of `.connect` statements with a union-find that keeps the
// name of the oldest group.
#include "query/old/connect.h"

#include <algorithm>
#include <iterator>
#include <unordered_set>
#include <utility>

#include "query/old/model.h"
#include "query/old/netkey.h"

namespace spice::query::old {

namespace {

using std::uint32_t;

// Union-find of the joined keys: the root of a set is the key of the node that
// its net keeps.
class Groups {
  public:
    // With path compression
    uint32_t find(uint32_t key) {
        uint32_t root = key;
        for (auto up = parent_.find(root); up != parent_.end(); up = parent_.find(root)) {
            root = up->second;
        }
        for (auto up = parent_.find(key); up != parent_.end() && up->second != root;
             up = parent_.find(key)) {
            key = std::exchange(up->second, root);
        }
        return root;
    }

    // Two new nodes make a group named `key1` (`connect_basic`); a new node joins
    // the other's group (`connect_chain`, `connect_chain_rev`); two groups keep
    // the older one's root (`connect2_two_groups`).
    void connect(uint32_t key1, uint32_t key2) {
        const uint32_t root1 = find(key1);
        const uint32_t root2 = find(key2);
        const bool grouped1 = born_.count(root1) != 0;
        const bool grouped2 = born_.count(root2) != 0;
        if (!grouped1 && !grouped2) {
            born_[key1] = made_++;
            parent_[key2] = key1;
        } else if (!grouped2) {
            parent_[key2] = root1;
        } else if (!grouped1) {
            parent_[key1] = root2;
        } else if (root1 != root2) {
            const bool first_is_older = born_[root1] < born_[root2];
            const uint32_t old = first_is_older ? root1 : root2;
            const uint32_t young = first_is_older ? root2 : root1;
            born_.erase(young);
            parent_[young] = old;
        }
    }

  private:
    std::unordered_map<uint32_t, uint32_t> parent_;
    std::unordered_map<uint32_t, uint32_t> born_; // by root: when its group was made
    uint32_t made_ = 0;                           // the number of groups made
};

// A statement of the first run that HSPICE may apply
bool applies(const Database& db, const ConnectDef& connect) {
    return connect.alter == 0 && maybe_taken(db, connect);
}

// The keys named by the statements of `id` that the definition uses (see
// `connect_unions`). Linear in the pins of the definition.
std::unordered_set<uint32_t> used_keys(const Database& db, DefId id) {
    const Def& def = db.def(id);
    std::unordered_set<uint32_t> named;
    for (const ConnectDef& connect : def.connects) {
        if (!applies(db, connect)) continue;
        named.insert(net_key(db, connect.node1));
        named.insert(net_key(db, connect.node2));
    }
    const GroundSyms ground(db);
    std::unordered_set<uint32_t> used{kGroundKey};
    auto use = [&](Sym node) {
        const uint32_t key = ground.key(node);
        if (named.count(key) != 0) used.insert(key);
    };
    for (Sym port : def.ports) use(port);
    for (const Element& e : def.elements) {
        if (e.alter != 0) continue;
        for (Sym pin : def.pins_of(e)) use(pin);
    }
    if (const dspf::IncludedDspf* dspf = dspf::included_dspf(db, id)) {
        std::uint32_t block = 0;
        for (const uint32_t key : named) {
            if (dspf->by_node.find(key, block) || dspf->blocks.by_name.find(key, block)) {
                used.insert(key);
            }
        }
    }
    return used;
}

} // namespace

std::uint32_t ConnectUnion::key(std::uint32_t key) const {
    auto joined = to.find(key);
    return joined == to.end() ? key : joined->second;
}

const ConnectedNet* ConnectUnion::net(std::uint32_t key) const {
    auto found = nets.find(key);
    return found == nets.end() ? nullptr : &found->second;
}

bool maybe_taken(const Database& db, const ConnectDef& connect) {
    return !connect.in_if() || db.if_taken[connect.branch] != Taken::No;
}

ConnectUnion join_connects(const Database& db, const Def& def,
                           const std::function<bool(std::uint32_t)>& used) {
    struct Node {
        uint32_t key;
        Sym name;
    };
    struct Join {
        uint32_t statement;
        uint32_t key1; // of its `node1`
    };
    ConnectUnion outcome;
    Groups groups;
    std::vector<Join> joins;
    std::vector<Node> nodes; // each node once, in the order of the statements
    std::unordered_set<uint32_t> seen;

    for (uint32_t i = 0; i < def.connects.size(); ++i) {
        const ConnectDef& connect = def.connects[i];
        const Node sides[2] = {{net_key(db, connect.node1), connect.node1},
                               {net_key(db, connect.node2), connect.node2}};
        if (sides[0].key == sides[1].key || !applies(db, connect)) continue;
        const Node* unused = std::find_if(std::begin(sides), std::end(sides),
                                          [&](const Node& side) { return !used(side.key); });
        if (unused != std::end(sides)) {
            outcome.unused.push_back({i, unused->name});
            continue;
        }
        for (const Node& side : sides) {
            if (seen.insert(side.key).second) nodes.push_back(side);
        }
        const bool ground_kept = groups.find(kGroundKey) == kGroundKey;
        groups.connect(sides[0].key, sides[1].key);
        const uint32_t kept = groups.find(kGroundKey);
        if (ground_kept && kept != kGroundKey) outcome.ground_lost.push_back({i, kept});
        joins.push_back({i, sides[0].key});
    }

    std::unordered_map<uint32_t, ConnectedNet> by_root;
    for (const Node& node : nodes) by_root[groups.find(node.key)].nodes.push_back(node.name);
    for (const Join& join : joins) {
        by_root[groups.find(join.key1)].statements.push_back(join.statement);
    }
    // The net that holds ground is ground, whatever name it keeps.
    const uint32_t ground_root = groups.find(kGroundKey);
    for (auto& [root, net] : by_root) {
        const uint32_t key = root == ground_root ? kGroundKey : root;
        net.ground_lost = key == kGroundKey && root != kGroundKey;
        for (Sym name : net.nodes) {
            const uint32_t own = net_key(db, name);
            if (own != key) outcome.to[own] = key;
        }
        outcome.nets.emplace(key, std::move(net));
    }
    return outcome;
}

std::unordered_map<std::uint32_t, ConnectUnion> connect_unions(const Database& db) {
    std::unordered_map<uint32_t, ConnectUnion> unions;
    for (uint32_t i = 0; i < db.defs.size(); ++i) {
        const Def& def = db.defs[i];
        if (def.connects.empty()) continue;
        const std::unordered_set<uint32_t> used = used_keys(db, DefId{i});
        auto is_used = [&](uint32_t key) { return used.count(key) != 0; };
        unions.emplace(i, join_connects(db, def, is_used));
    }
    return unions;
}

const ConnectUnion* connect_outcome(const Database& db, DefId def) {
    auto found = db.connect_unions.find(def.index);
    return found == db.connect_unions.end() ? nullptr : &found->second;
}

ConnectProblem connect_problem(const Database& db, DefId def, const ConnectDef& connect,
                               Sym& node) {
    const std::vector<Sym>& ports = db.def(def).ports;
    auto is_port = [&](Sym name) {
        return std::find(ports.begin(), ports.end(), name) != ports.end();
    };
    if (net_key(db, connect.node1) == net_key(db, connect.node2)) return ConnectProblem::SameNode;
    if (is_port(connect.node1) && is_port(connect.node2)) return ConnectProblem::TwoPorts;
    for (Sym name : {connect.node1, connect.node2}) {
        if (db.name(name).find('.') != std::string_view::npos) {
            node = name;
            return ConnectProblem::Hierarchical;
        }
    }
    return ConnectProblem::None;
}

} // namespace spice::query::old
