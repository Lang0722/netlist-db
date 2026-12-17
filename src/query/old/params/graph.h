// The graph of the definitions that took part in the values of one call,
// the frames of the evaluations in progress, and the answers read from them.
#pragma once

#include <cstdint>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "query/answers.h"
#include "query/old/params/fail.h"

namespace spice::query::old {

// "No node": a value with no definition, or a cycle
constexpr std::uint32_t kNoValueNode = UINT32_MAX;

struct Val {
    Outcome value;
    std::uint32_t node = kNoValueNode;
    Taint taint;

    static Val plain(Outcome value) { return {std::move(value), kNoValueNode, {}}; }

    // A memo hit computes nothing, so it meets nothing.
    Val memoized() const { return {value, node, {}}; }
};

// What one evaluation collects: the nodes that its text uses, and the
// caveats of the text itself.
struct Frame {
    std::vector<std::uint32_t> deps;
    std::vector<std::string> caveats;
    // The function-lookup notes (by id) already in `caveats`
    std::unordered_set<std::uint32_t> notes;
    Taint taint;

    void read(const Val& value) {
        if (value.node != kNoValueNode) deps.push_back(value.node);
        taint.merge(value.taint);
    }
    void take(Frame other);
};

struct Evaluated {
    Outcome value;
    Frame frame;
};

// A node is one winning definition at one level of evaluation, one function
// call, or `temper`. The nodes form a graph with no cycle; a chain is a walk
// of it, so a name used many times costs one node.
class Graph {
  public:
    std::uint32_t add(ChainStep step, Frame frame);

    void open() { frames_.emplace_back(); }
    Frame close();
    Frame& top() { return frames_.back(); }

    // The chain is `root` (if any), then the nodes below `frame.deps`, depth
    // first, each once; the caveats are those of `frame`, then of the nodes.
    Resolved answer(std::string name, const Outcome& value, const ChainStep* root,
                    const Frame& frame) const;

    // The caveats of `node` and below, as `answer` lists them
    std::vector<std::string> node_caveats(std::uint32_t node) const;

  private:
    struct Node {
        ChainStep step;
        std::vector<std::string> caveats; // of this definition's own text
        std::vector<std::uint32_t> deps;
        bool quiet = true; // neither this node nor a node it depends on has a caveat
    };

    std::vector<Node> nodes_;
    std::vector<Frame> frames_;
};

} // namespace spice::query::old
