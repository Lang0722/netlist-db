#include "signal/states.h"

#include <algorithm>
#include <cstddef>

#include "signal/net_list.h"

namespace spice::signal {

using std::size_t;

namespace {

// The steps of a loop: two gates, or two with a transmission gate between them
constexpr size_t kLongestLoop = 4;
constexpr size_t kMostPasses = 32; // that are followed from a net

} // namespace

// The nets that turn `net` on and off by themselves, and those that reach it through transistors
void StateTable::read_edges(Net net, std::vector<Edge>& edges) {
    edges.clear();
    const Stage& stage = stages_.of(net);
    for (const Stage::Way& way : stage.ways) {
        std::uint8_t ends = way.ends;
        if (!stage.is_static && (ends == Stage::kPUp || ends == Stage::kNDown)) {
            // The gate of both transistors of an inverter whose supply comes through others
            for (const Stage::Pass& pass : stage.passes) {
                for (const Gate& gate : pass.gates) {
                    if (gate.net != way.gate.net) continue;
                    if (gate.type == 'n') ends |= Stage::kNDown;
                    if (gate.type == 'p') ends |= Stage::kPUp;
                }
            }
        }
        if (ends == (Stage::kNDown | Stage::kPUp)) edges.push_back(Edge{way.gate.net, -1, true});
        if (ends == (Stage::kNUp | Stage::kPDown)) edges.push_back(Edge{way.gate.net, 1, true});
    }
    for (const PinAt& pin : ties_.on(net).blocks) {
        for (const ModelInput& input : ties_.pin_model(pin).inputs) {
            if (!input.is_strong || input.is_held || input.sense == 0) continue;
            edges.push_back(Edge{ties_.flat().net_at(PinAt{pin.place, pin.line, input.node}),
                                 input.sense, !input.is_way});
        }
    }
    if (stage.is_static) return;
    for (size_t k = 0; k < stage.passes.size() && k < kMostPasses; ++k) {
        edges.push_back(Edge{stage.passes[k].to, 1, false});
    }
}

// Whether the nets of `path`, each of which the one before it follows, lead back to the first one
// with no inversion in all
bool StateTable::find_loop(std::vector<Net>& path, int sense, bool has_gate) {
    std::vector<Edge> edges;
    read_edges(path.back(), edges);
    for (const Edge& edge : edges) {
        if (edge.from == path.front() && sense * edge.sense > 0 && (has_gate || edge.is_gate)) {
            return true;
        }
    }
    if (path.size() == kLongestLoop) return false;
    for (const Edge& edge : edges) {
        if (contains(path, edge.from) || ties_.flat().supply(edge.from) != 0) continue;
        path.push_back(edge.from);
        if (find_loop(path, sense * edge.sense, has_gate || edge.is_gate)) return true;
        path.pop_back();
    }
    return false;
}

Net StateTable::top_of(Net net) {
    while (loops_.size() <= net) loops_.push_back(static_cast<Net>(loops_.size()));
    while (loops_[net] != net) net = loops_[net];
    return net;
}

bool StateTable::has(Net net) {
    constexpr std::uint8_t kYes = 2, kNo = 1;
    const auto known = [this](Net n) -> std::uint8_t& {
        if (n >= known_.size()) known_.resize(n + n / 2 + 16, 0);
        return known_[n];
    };
    if (known(net) != 0) return known(net) == kYes;
    std::vector<Net> path = {net};
    if (!find_loop(path, 1, false)) {
        known(net) = kNo;
        return false;
    }
    for (const Net member : path) {
        known(member) = kYes;
        const Net a = top_of(net), b = top_of(member);
        loops_[std::max(a, b)] = std::min(a, b);
    }
    return true;
}

std::vector<StateTable::Member> StateTable::loop_of(Net net) {
    std::vector<Member> loop = {Member{net, 1}};
    std::vector<Edge> edges;
    for (size_t k = 0; k < loop.size(); ++k) {
        const Member at = loop[k];
        read_edges(at.net, edges);
        for (const Edge& edge : edges) {
            const bool is_known = std::any_of(loop.begin(), loop.end(), [&](const Member& known) {
                return known.net == edge.from;
            });
            if (is_known || !has(edge.from) || !is_one_loop(edge.from, net)) continue;
            loop.push_back(Member{edge.from, at.sense * edge.sense});
        }
    }
    return loop;
}

} // namespace spice::signal
