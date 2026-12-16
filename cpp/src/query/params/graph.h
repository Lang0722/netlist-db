// The output of one call of the resolution of parameters: a graph of the
// definitions that took part in the values, the frames of the evaluations
// in progress, and the answer (value, chain, caveats) read from them.
#pragma once

#include <cstdint>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "query/answers.h"
#include "query/params/fail.h"

namespace spice::query {

// "No node": a value with no definition, or a cycle
constexpr std::uint32_t kNoValueNode = UINT32_MAX;

// A value and the node that gave it, and what its computation met
struct Val {
    Outcome value;
    std::uint32_t node = kNoValueNode;
    Taint taint;

    // A value with no node, whose computation met nothing
    static Val plain(Outcome value) { return {std::move(value), kNoValueNode, {}}; }

    // The value as a memo gives it again: its computation is not done
    // again, so it meets nothing.
    Val memoized() const { return {value, node, {}}; }
};

// What one evaluation collects: the nodes of the names and functions that
// its text uses, and the caveats of the text itself.
struct Frame {
    std::vector<std::uint32_t> deps;
    std::vector<std::string> caveats;
    // The notes of the function lookup (by id) that are in `caveats`
    std::unordered_set<std::uint32_t> notes;
    Taint taint; // what the values that it read met

    // The frame of an evaluation that read `value` takes its node and
    // what it met.
    void read(const Val& value) {
        if (value.node != kNoValueNode) deps.push_back(value.node);
        taint.merge(value.taint);
    }
    // The frame takes what the evaluation of `other` collected
    void take(Frame other);
};

// The value of a text, and what its evaluation collected
struct Evaluated {
    Outcome value;
    Frame frame;
};

// The nodes of one call, and the frames of the evaluations in progress.
//
// A node is a definition that took part in a value: one for each winning
// definition and level of evaluation, each function call and `temper`.
// The nodes of one call form a graph with no cycle; a chain is a walk of
// it, so a name used many times costs one node.
class Graph {
  public:
    // Adds the node of `step`, whose text's evaluation collected `frame`
    std::uint32_t add(ChainStep step, Frame frame);

    // An evaluation starts: its frame collects what it uses. `close` ends
    // the evaluation that the last `open` started.
    void open() { frames_.emplace_back(); }
    Frame close();
    // The frame of the evaluation in progress
    Frame& top() { return frames_.back(); }

    // The answer for `name`: its value, the chain (`root` when there is
    // one, then the nodes that `frame.deps` use, depth first, each once)
    // and the caveats (those of `frame`, then those of the nodes).
    Resolved answer(std::string name, const Outcome& value, const ChainStep* root,
                    const Frame& frame) const;

    // The caveats of the node `node` and of the nodes it depends on, as
    // `answer` lists them, without the chain; the walk passes over the
    // nodes with no caveat below them.
    std::vector<std::string> node_caveats(std::uint32_t node) const;

  private:
    struct Node {
        ChainStep step;
        std::vector<std::string> caveats; // of the text of this definition itself
        std::vector<std::uint32_t> deps;  // the nodes that its text uses, in order
        bool quiet = true; // neither this node nor a node it depends on has a caveat
    };

    std::vector<Node> nodes_;
    std::vector<Frame> frames_;
};

} // namespace spice::query
