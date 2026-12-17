#include "query/old/params/graph.h"

#include <cmath>
#include <string_view>

#include "query/old/params/reasons.h"

namespace spice::query::old {

namespace {

// The caveats of an answer, each once, in the order they are met
class Caveats {
  public:
    void add(const std::vector<std::string>& caveats) {
        for (const std::string& caveat : caveats) {
            if (known_.insert(caveat).second) list_.push_back(caveat);
        }
    }
    std::vector<std::string> take() { return std::move(list_); }

  private:
    std::vector<std::string> list_;
    std::unordered_set<std::string_view> known_; // of the caveats of the nodes and the frame
};

} // namespace

void Frame::take(Frame other) {
    deps.insert(deps.end(), other.deps.begin(), other.deps.end());
    for (std::string& caveat : other.caveats) caveats.push_back(std::move(caveat));
    taint.merge(other.taint);
}

std::uint32_t Graph::add(ChainStep step, Frame frame) {
    bool quiet = frame.caveats.empty();
    for (std::uint32_t dep : frame.deps) quiet = quiet && nodes_[dep].quiet;
    nodes_.push_back({std::move(step), std::move(frame.caveats), std::move(frame.deps), quiet});
    return static_cast<std::uint32_t>(nodes_.size() - 1);
}

Frame Graph::close() {
    Frame frame = std::move(frames_.back());
    frames_.pop_back();
    return frame;
}

Resolved Graph::answer(std::string name, const Outcome& value, const ChainStep* root,
                       const Frame& frame) const {
    Resolved answer;
    answer.name = std::move(name);
    if (root != nullptr) answer.chain.push_back(*root);
    Caveats caveats;
    caveats.add(frame.caveats);
    std::unordered_set<std::uint32_t> seen;
    std::vector<std::uint32_t> todo(frame.deps.rbegin(), frame.deps.rend());
    while (!todo.empty()) {
        std::uint32_t id = todo.back();
        todo.pop_back();
        if (!seen.insert(id).second) continue;
        const Node& node = nodes_[id];
        answer.chain.push_back(node.step);
        caveats.add(node.caveats);
        todo.insert(todo.end(), node.deps.rbegin(), node.deps.rend());
    }
    answer.caveats = caveats.take();
    if (!value.ok) {
        answer.unresolved = value.fail.why;
    } else if (!std::isfinite(value.number)) {
        answer.unresolved = reasons::kOutOfRange;
    } else {
        answer.has_value = true;
        answer.value = value.number;
    }
    return answer;
}

std::vector<std::string> Graph::node_caveats(std::uint32_t node) const {
    Caveats caveats;
    std::unordered_set<std::uint32_t> seen;
    std::vector<std::uint32_t> todo;
    if (node != kNoValueNode) todo.push_back(node);
    while (!todo.empty()) {
        std::uint32_t id = todo.back();
        todo.pop_back();
        if (nodes_[id].quiet || !seen.insert(id).second) continue;
        caveats.add(nodes_[id].caveats);
        todo.insert(todo.end(), nodes_[id].deps.rbegin(), nodes_[id].deps.rend());
    }
    return caveats.take();
}

} // namespace spice::query::old
