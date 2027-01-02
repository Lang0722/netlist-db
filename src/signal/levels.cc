#include "signal/levels.h"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace spice::signal {

using std::size_t;

namespace {

constexpr size_t kMostGates = 8;   // of a stage; one with more tells nothing
constexpr size_t kMostLevels = 24; // that one comes with: an address decoder in two steps

bool has(const std::vector<Level>& levels, const Level& level) {
    return std::any_of(levels.begin(), levels.end(), [&](const Level& known) {
        return known.net == level.net && known.is_high == level.is_high;
    });
}

} // namespace

void LevelSet::add(const std::vector<Level>& levels) {
    for (const Level& level : levels) {
        const auto place =
            std::lower_bound(levels_.begin(), levels_.end(), level.net,
                             [](const Level& known, Net net) { return known.net < net; });
        if (place == levels_.end() || place->net != level.net) levels_.insert(place, level);
    }
}

bool LevelSet::has(const Level& level) const {
    const auto place =
        std::lower_bound(levels_.begin(), levels_.end(), level.net,
                         [](const Level& known, Net net) { return known.net < net; });
    return place != levels_.end() && place->net == level.net && place->is_high == level.is_high;
}

std::vector<Level> LevelTable::needed(Net net, bool is_up) {
    std::vector<Level> levels;
    bool is_first = true;
    // Of more gates on one net, what all of them need: they are parallel.
    const auto meet = [&](std::vector<Level> more) {
        if (!is_first) {
            more.erase(std::remove_if(more.begin(), more.end(),
                                      [&](const Level& level) { return !has(levels, level); }),
                       more.end());
        }
        levels = std::move(more);
        is_first = false;
    };
    const Stage& stage = stages_.of(net);
    if (stage.up || stage.down) {
        std::vector<Level> own;
        const bool is_known = (is_up ? stage.up : stage.down) && stage.ways.size() <= kMostGates;
        for (size_t k = 0; is_known && k < stage.ways.size(); ++k) {
            const Gate& gate = stage.ways[k].gate;
            for (const char type : {'n', 'p'}) {
                if (!stage.ways[k].has(type)) continue;
                const Stage rest = stages_.without(net, {}, {Gate{gate.net, type, gate.at}});
                if (!(is_up ? rest.up : rest.down)) own.push_back(Level{gate.net, type == 'n'});
            }
        }
        meet(std::move(own));
    }
    for (const PinAt& pin : ties_.on(net).blocks) {
        const PinModel& model = ties_.pin_model(pin);
        std::vector<Level> own;
        for (const ModelGate& need : is_up ? model.needs_up : model.needs_down) {
            const Net gate = ties_.flat().net_at(PinAt{pin.place, pin.line, need.node});
            own.push_back(Level{gate, need.type == 'n'});
        }
        meet(std::move(own));
    }
    return levels;
}

// Whether gates alone give the net its voltage, and always do
bool LevelTable::is_static(Net net) {
    const Flat& flat = ties_.flat();
    if (flat.supply(net) != 0 || flat.leads_outside(net)) return false;
    const Ties& ties = ties_.on(net);
    if (!ties.sources.empty() || !ties.unknown.empty()) return false;
    const Stage& stage = stages_.of(net);
    return (stage.is_static || (!stage.up && !stage.down)) &&
           std::all_of(ties.blocks.begin(), ties.blocks.end(),
                       [&](const PinAt& pin) { return ties_.pin_model(pin).is_static; });
}

const std::vector<Level>& LevelTable::with(const Level& level) {
    PerNet<std::vector<Level>>& known = level.is_high ? high_ : low_;
    if (const std::vector<Level>* levels = known.find(level.net)) return *levels;
    std::vector<Level> levels = {level};
    for (size_t k = 0; k < levels.size() && levels.size() < kMostLevels; ++k) {
        const Level at = levels[k];
        if (!is_static(at.net)) continue;
        for (const Level& next : needed(at.net, at.is_high)) {
            const bool is_known = std::any_of(levels.begin(), levels.end(), [&](const Level& one) {
                return one.net == next.net;
            });
            if (!is_known && ties_.flat().supply(next.net) == 0) levels.push_back(next);
        }
    }
    return known.add(level.net, std::move(levels));
}

} // namespace spice::signal
