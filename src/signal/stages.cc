#include "signal/stages.h"

#include <algorithm>
#include <cstddef>
#include <numeric>
#include <utility>

#include "signal/net_list.h"

namespace spice::signal {

using std::size_t;

namespace {

// A net between more nets than this is no node of a stack.
constexpr size_t kMostNeighbors = 8;
constexpr size_t kMostInner = 2000; // of a stage

constexpr std::uint8_t kUp = 1, kDown = 2; // the sides of a stage

class StageMaker {
  public:
    StageMaker(StageTable& stages, TieTable& ties, Net net, const std::vector<Net>& closed,
               const std::vector<Gate>& off)
        : stages_(stages), ties_(ties), flat_(ties.flat()), closed_(closed), off_(off), net_(net) {}

    Stage make() {
        gather();
        drop_dead_ends();
        find_sides();
        add_ways();
        add_passes();
        return std::move(made_);
    }

  private:
    // A link of one of `nets_` to another one, or out of the stage
    struct End {
        std::uint32_t from = 0; // in `nets_`
        std::uint32_t to = 0;   // the same; kSupply or kSignal for a way out
        const Link* link = nullptr;
    };
    static constexpr std::uint32_t kSupply = 0xFFFFFFFF, kSignal = 0xFFFFFFFE;

    void gather() {
        nets_.add(net_);
        inner_.emplace_back();
        for (std::uint32_t k = 0; k < nets_.size(); ++k) {
            inner_[k].first_end = ends_.size();
            if (nets_.size() < kMostInner) {
                for (const Link& link : ties_.on(nets_[k]).links) add_end(k, link);
            }
            inner_[k].last_end = ends_.size();
        }
    }

    void add_end(std::uint32_t k, const Link& link) {
        if (link.to == net_) inner_[k].leads_back = true;
        if (link.to == net_ || contains(closed_, link.to) || is_off(link)) return;
        if (flat_.supply(link.to) != 0) {
            ends_.push_back(End{k, kSupply, &link});
        } else if (stages_.is_inner(link.to)) {
            const std::uint32_t at = nets_.add(link.to);
            if (at == inner_.size()) {
                inner_.emplace_back();
                inner_[at].back = k;
            }
            if (inner_[at].back == k) inner_[at].in.push_back(ends_.size());
            ends_.push_back(End{k, at, &link});
        } else {
            ends_.push_back(End{k, kSignal, &link});
        }
    }

    bool is_off(const Link& link) const {
        return std::any_of(off_.begin(), off_.end(), [&](const Gate& off) {
            return std::any_of(link.gates.begin(), link.gates.end(), [&](const Gate& gate) {
                return gate.net == off.net && gate.type == off.type;
            });
        });
    }

    // Keeps the inner nets that are on a way to a supply, seen without the signals.
    void drop_dead_ends() {
        std::vector<std::uint32_t> open(nets_.size());
        std::iota(open.begin(), open.end(), 0u);
        for (size_t at = 0; at < open.size(); ++at) {
            const std::uint32_t k = open[at];
            if (k == 0 || !inner_[k].is_used || has_two_neighbors(k)) continue;
            inner_[k].is_used = false;
            for (size_t e = inner_[k].first_end; e < inner_[k].last_end; ++e) {
                if (ends_[e].to < nets_.size()) open.push_back(ends_[e].to);
            }
        }
    }

    bool has_two_neighbors(std::uint32_t k) const {
        size_t neighbors = inner_[k].leads_back ? 1 : 0;
        Net one = net_;
        for (size_t e = inner_[k].first_end; e < inner_[k].last_end; ++e) {
            const End& end = ends_[e];
            if (end.to == kSignal || (end.to != kSupply && !inner_[end.to].is_used)) continue;
            if (neighbors == 0 || end.link->to != one) ++neighbors;
            one = end.link->to;
            if (neighbors > 1) return true;
        }
        return false;
    }

    // Which supplies each group of inner nets leads to. Two that meet are in one group.
    void find_sides() {
        group_.resize(nets_.size());
        std::iota(group_.begin(), group_.end(), 0u);
        for (const End& end : ends_) {
            if (end.from != 0 && end.to < nets_.size()) {
                group_[group_of(end.from)] = group_of(end.to);
            }
        }
        sides_.assign(nets_.size(), 0);
        for (const End& end : ends_) {
            if (end.to != kSupply || end.from == 0 || !inner_[end.from].is_used) continue;
            sides_[group_of(end.from)] |= side_of(end);
        }
    }

    std::uint32_t group_of(std::uint32_t k) {
        while (group_[k] != k) k = group_[k] = group_[group_[k]];
        return k;
    }
    std::uint8_t side_of(const End& end) const {
        return flat_.supply(end.link->to) == 'p' ? kUp : kDown;
    }

    void add_ways() {
        std::vector<bool> is_on(nets_.size(), false); // from the net without a gate between them
        is_on[0] = true;
        std::uint8_t always = 0;
        for (const End& end : ends_) {
            if (end.to == kSignal || !inner_[end.from].is_used) continue;
            std::uint8_t side = 0;
            if (end.to == kSupply) {
                side = side_of(end);
                const Net rail = end.link->to;
                if (flat_.node(rail) != kGround && !has_rail(rail)) {
                    made_.rails.push_back(Stage::Rail{rail, end.link->far});
                }
            } else {
                if (!inner_[end.to].is_used || end.from > end.to) continue; // (each is there twice)
                side = sides_[group_of(end.to)];
            }
            if (end.from == 0) {
                if (!made_.up && !made_.down) made_.at = end.link->at;
                made_.up = made_.up || (side & kUp) != 0;
                made_.down = made_.down || (side & kDown) != 0;
            }
            if (end.link->gates.empty() && is_on[end.from]) {
                if (end.to == kSupply) {
                    always |= side;
                } else {
                    is_on[end.to] = true;
                }
            }
            for (const Gate& gate : end.link->gates) {
                // (a transistor with its gate on the net itself is a load)
                if (gate.net != net_) add_way(gate, side);
            }
        }
        // Something is always on: a gate has each input at an N transistor to the ground and at a
        // P transistor to the supply.
        made_.is_static =
            made_.up && made_.down &&
            (always != 0 ||
             std::all_of(made_.ways.begin(), made_.ways.end(), [](const Stage::Way& way) {
                 return (way.ends & (Stage::kNDown | Stage::kNUp)) != 0 &&
                        (way.ends & (Stage::kPDown | Stage::kPUp)) != 0;
             }));
    }

    bool has_rail(Net net) const {
        return std::any_of(made_.rails.begin(), made_.rails.end(),
                           [&](const Stage::Rail& rail) { return rail.net == net; });
    }

    void add_way(const Gate& gate, std::uint8_t side) {
        const std::uint32_t at = gates_.add(gate.net);
        if (at == made_.ways.size()) {
            made_.ways.push_back(Stage::Way{gate, 0});
        } else if (flat_.is_before(gate.at, made_.ways[at].gate.at)) {
            made_.ways[at].gate.at = gate.at;
        }
        std::uint8_t ends = made_.ways[at].ends;
        const bool up = (side & kUp) != 0, down = (side & kDown) != 0;
        if (gate.type != 'p') {
            if (up) ends |= Stage::kNUp;
            if (down) ends |= Stage::kNDown;
        }
        if (gate.type != 'n') {
            if (up) ends |= Stage::kPUp;
            if (down) ends |= Stage::kPDown;
        }
        made_.ways[at].ends = ends;
    }

    // The other signals, each by the shortest way to it
    void add_passes() {
        NetList signals;
        std::vector<size_t> pass_of; // in `passes`, by the place in `signals`
        constexpr size_t kNone = ~size_t{0};
        for (const End& end : ends_) {
            if (end.to != kSignal) continue;
            const std::uint32_t at = signals.add(end.link->to);
            if (at == pass_of.size()) pass_of.push_back(kNone);
            if (pass_of[at] != kNone) {
                // The other transistor of the same transmission gate
                Stage::Pass& pass = made_.passes[pass_of[at]];
                if (pass.between.empty() && end.from == 0) {
                    for (const Gate& gate : end.link->gates) pass.gates.push_back(gate);
                    if (flat_.is_before(end.link->far, pass.far)) {
                        pass.at = end.link->at;
                        pass.far = end.link->far;
                    }
                }
                continue;
            }
            Stage::Pass pass;
            if (!read_pass(end, pass)) continue;
            pass_of[at] = made_.passes.size();
            made_.passes.push_back(std::move(pass));
        }
    }

    // False when the transistors on the way are never on together
    bool read_pass(const End& end, Stage::Pass& pass) {
        pass.to = end.link->to;
        pass.far = end.link->far;
        pass.at = end.link->at;
        pass.gates = end.link->gates;
        for (std::uint32_t k = end.from; k != 0; k = inner_[k].back) {
            if (sides_[group_of(k)] != 0) pass.between.push_back(nets_[k]);
            for (const size_t e : inner_[k].in) { // between it and the one before
                const Link& link = *ends_[e].link;
                if (exclude(pass.gates, link.gates)) return false;
                pass.gates.insert(pass.gates.end(), link.gates.begin(), link.gates.end());
                pass.at = link.at;
            }
        }
        return true;
    }

    struct Inner {
        std::uint32_t back = 0; // the net before it on the way from the first one
        std::vector<size_t> in; // the links from there, in `ends_`
        size_t first_end = 0;   // its own links
        size_t last_end = 0;
        bool leads_back = false; // to the net of the stage
        bool is_used = true;     // no dead end
    };

    StageTable& stages_;
    TieTable& ties_;
    Flat& flat_;
    const std::vector<Net>& closed_;
    const std::vector<Gate>& off_;
    const Net net_;
    NetList nets_; // the net, then those between its transistors
    std::vector<Inner> inner_; // of each of them
    std::vector<End> ends_;
    std::vector<std::uint32_t> group_;
    std::vector<std::uint8_t> sides_; // by group
    NetList gates_;                   // of `made_.ways`
    Stage made_;
};

} // namespace

bool exclude(const std::vector<Gate>& a, const std::vector<Gate>& b) {
    return std::any_of(a.begin(), a.end(), [&](const Gate& x) {
        return std::any_of(b.begin(), b.end(), [&](const Gate& y) {
            return x.net == y.net && x.type != y.type && x.type != 0 && y.type != 0;
        });
    });
}

const Stage& StageTable::of(Net net) {
    if (const Stage* known = stages_.find(net)) return *known;
    return stages_.add(net, without(net, {}, {}));
}

Stage StageTable::without(Net net, const std::vector<Net>& closed, const std::vector<Gate>& off) {
    return StageMaker(*this, ties_, net, closed, off).make();
}

bool StageTable::is_inner(Net net) {
    constexpr std::uint8_t kYes = 2, kNo = 1;
    if (net >= inner_.size()) inner_.resize(net + net / 2 + 16, 0);
    if (inner_[net] != 0) return inner_[net] == kYes;
    const Flat& flat = ties_.flat();
    bool is_one = flat.supply(net) == 0 && !flat.leads_outside(net);
    if (is_one) {
        const Ties& ties = ties_.on(net);
        is_one = !ties.is_read && ties.blocks.empty() && ties.sources.empty() &&
                 ties.unknown.empty();
        char type = '-';
        std::vector<Net> neighbors;
        for (const Link& link : ties.links) {
            if (!is_one) break;
            if (link.type != '-') {
                is_one = link.type != 'b' && (type == '-' || type == link.type);
                type = link.type;
            }
            if (!contains(neighbors, link.to)) neighbors.push_back(link.to);
            if (neighbors.size() > kMostNeighbors) is_one = false;
        }
    }
    inner_[net] = is_one ? kYes : kNo;
    return is_one;
}

} // namespace spice::signal
