// Joins the nodes of the `.connect` statements of one level: a union-find
// whose root names its net.
#include "netlist/connect.h"

#include <unordered_set>

#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

constexpr std::size_t kNoGroup = SIZE_MAX;

// The nodes named by the statements, with the nets they are in: a
// union-find whose root names its net
class Nets {
  public:
    // The node of the key `key` (`name` as written, the first time)
    std::size_t node(const std::string& key, string_view name) {
        auto found = index_.find(key);
        if (found != index_.end()) return found->second;
        std::size_t id = parent_.size();
        index_.emplace(key, id);
        parent_.push_back(id);
        born_.push_back(kNoGroup);
        names_.push_back(name);
        keys_.push_back(key);
        return id;
    }

    std::size_t find(std::size_t id) {
        std::size_t root = id;
        while (parent_[root] != root) root = parent_[root];
        while (parent_[id] != root) {
            std::size_t up = parent_[id];
            parent_[id] = root;
            id = up;
        }
        return root;
    }

    // Two new nodes make a net named by `a`; a new node joins the net of
    // the other; two nets keep the root of the older one.
    void join(std::size_t a, std::size_t b) {
        std::size_t root_a = find(a);
        std::size_t root_b = find(b);
        bool grouped_a = born_[root_a] != kNoGroup;
        bool grouped_b = born_[root_b] != kNoGroup;
        if (!grouped_a && !grouped_b) {
            born_[a] = made_++;
            parent_[b] = a;
        } else if (!grouped_b) {
            parent_[root_b] = root_a;
        } else if (!grouped_a) {
            parent_[root_a] = root_b;
        } else if (root_a != root_b) {
            bool a_older = born_[root_a] < born_[root_b];
            parent_[a_older ? root_b : root_a] = a_older ? root_a : root_b;
        }
    }

    // The ground node, or kNoGroup when no statement names ground
    std::size_t ground() const {
        auto found = index_.find("0");
        return found == index_.end() ? kNoGroup : found->second;
    }

    // The root of the net of ground, or kNoGroup
    std::size_t ground_root() {
        std::size_t ground = this->ground();
        return ground == kNoGroup ? kNoGroup : find(ground);
    }

    std::size_t size() const { return parent_.size(); }
    string_view name(std::size_t id) const { return names_[id]; }
    const std::string& key(std::size_t id) const { return keys_[id]; }

  private:
    std::unordered_map<std::string, std::size_t> index_;
    std::vector<std::size_t> parent_;
    std::vector<std::size_t> born_; // of a root: when its net was made
    std::vector<string_view> names_;
    std::vector<std::string> keys_;
    std::size_t made_ = 0; // the nets made so far
};

// The problem of the form of a statement, else false
bool form_problem(const std::string (&keys)[2], const string_view (&names)[2],
                  const std::unordered_set<std::string>& ports, ConnectProblem& problem) {
    if (keys[0] == keys[1]) {
        problem.kind = ConnectProblem::Kind::SameNode;
        return true;
    }
    if (ports.count(keys[0]) != 0 && ports.count(keys[1]) != 0) {
        problem.kind = ConnectProblem::Kind::TwoPorts;
        return true;
    }
    for (string_view name : names) {
        if (name.find('.') != string_view::npos) {
            problem.kind = ConnectProblem::Kind::Hierarchical;
            problem.node = name;
            return true;
        }
    }
    return false;
}

} // namespace

void node_key(string_view node, std::string& key) {
    if (is_ground_name(node)) {
        key = "0";
        return;
    }
    key.assign(node);
    for (char& c : key) c = ascii_lower(c);
}

std::string node_key(string_view node) {
    std::string key;
    node_key(node, key);
    return key;
}

string_view ConnectJoins::node_of(string_view node) const {
    if (joined.empty()) return node;
    auto found = joined.find(node_key(node));
    return found == joined.end() ? node : found->second;
}

ConnectJoins join_nodes(const std::vector<const Item<Connect>*>& statements,
                        const std::vector<string_view>& ports,
                        const std::vector<string_view>& used) {
    std::unordered_set<std::string> port_keys;
    for (string_view port : ports) port_keys.insert(node_key(port));
    std::unordered_set<std::string> used_keys = port_keys;
    for (string_view node : used) used_keys.insert(node_key(node));
    used_keys.insert("0");

    ConnectJoins out;
    Nets nets;
    for (std::size_t k = 0; k < statements.size(); ++k) {
        const Item<Connect>& statement = *statements[k];
        const string_view names[2] = {statement.text(statement->node1),
                                      statement.text(statement->node2)};
        const std::string keys[2] = {node_key(names[0]), node_key(names[1])};

        // The first side that the level does not use, or 2
        std::size_t unused = 0;
        while (unused < 2 && used_keys.count(keys[unused]) != 0) ++unused;
        ConnectProblem problem;
        problem.statement = k;
        bool has_problem = form_problem(keys, names, port_keys, problem);
        if (!has_problem && unused < 2) {
            problem.kind = ConnectProblem::Kind::Unused;
            problem.node = names[unused];
            has_problem = true;
        }
        if (has_problem) out.problems.push_back(problem);
        if (keys[0] == keys[1] || unused < 2) continue;

        std::size_t a = nets.node(keys[0], names[0]);
        std::size_t b = nets.node(keys[1], names[1]);
        bool ground_kept = nets.ground_root() == nets.ground();
        nets.join(a, b);
        if (ground_kept && nets.ground_root() != nets.ground()) {
            ConnectProblem replaced;
            replaced.kind = ConnectProblem::Kind::GroundReplaced;
            replaced.statement = k;
            replaced.node = nets.name(nets.ground_root());
            out.problems.push_back(replaced);
        }
    }

    std::size_t ground = nets.ground();
    std::size_t ground_root = nets.ground_root();
    for (std::size_t id = 0; id < nets.size(); ++id) {
        std::size_t root = nets.find(id);
        if (root == ground_root) {
            if (id != ground) out.joined.emplace(nets.key(id), "0");
        } else if (root != id) {
            out.joined.emplace(nets.key(id), nets.name(root));
        }
    }
    return out;
}

} // namespace spice
