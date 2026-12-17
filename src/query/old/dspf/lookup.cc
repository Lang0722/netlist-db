#include "query/old/dspf/lookup.h"

#include <algorithm>
#include <string>
#include <string_view>

#include "query/old/dspf/logical.h"
#include "query/old/dspf/parasitics.h"
#include "query/old/netkey.h"
#include "query/old/show.h"

namespace spice::query::old::dspf {

namespace {

using std::string;
using std::string_view;

// How the net asked reaches a block found at another level
enum class Via : std::uint8_t {
    PathBelow, // the block names it by its path below a scope above it
    Ports,     // ports join it to the net of the block, at a level above
};

// A block found at another level than the one asked
struct Hit {
    const DspfBlocks* blocks = nullptr;
    std::uint32_t block = 0;
    Parasitics parasitics;
    std::size_t owner = 0; // the level whose scope owns the block
    Via via = Via::Ports;
};

// The block of the net at `level` itself: of its logical net in an included
// DSPF, else of a back-annotated file for that scope.
bool own_block(const Database& db, const std::vector<ChainLevel>& levels, std::size_t level,
               std::uint32_t key, Hit& hit) {
    const NetScope& at = levels[level].at;
    const LogicalNet net = logical_net(db, DefNets(db, at.def()), key);
    if (net.dspf != nullptr) {
        const DspfBlocks& blocks = net.dspf->blocks;
        hit = Hit{&blocks, net.block, block_parasitics(blocks, net.block), level, Via::Ports};
        return true;
    }
    for (const BackAnnotatedDspf& dspf : db.sim_dspf) {
        std::uint32_t block = 0;
        if (!dspf.target.matches(at.path, at.def()) || !dspf.blocks.by_name.find(key, block)) {
            continue;
        }
        hit = Hit{&dspf.blocks, block, block_parasitics(dspf, block), level, Via::Ports};
        return true;
    }
    return false;
}

// A block that a back-annotated file names by its path below a scope above
// `level`, the nearest scope first.
bool block_below_scopes(const Database& db, const std::vector<ChainLevel>& levels,
                        std::size_t level, std::uint32_t key, Via via, Hit& hit) {
    const string_view here = levels[level].at.path;
    for (std::size_t owner = level; owner-- > 0;) {
        const NetScope& at = levels[owner].at;
        if (!at.path.empty() && here.size() <= at.path.size()) return false;
        const string_view below = at.path.empty() ? here : here.substr(at.path.size() + 1);
        for (const BackAnnotatedDspf& dspf : db.sim_dspf) {
            std::uint32_t block = 0;
            if (!dspf.target.matches(at.path, at.def())) continue;
            if (!dspf.fit.below.block(below, key, block)) continue;
            hit = Hit{&dspf.blocks, block, block_parasitics(dspf, block), owner, via};
            return true;
        }
    }
    return false;
}

// The parent's nets that the ports join the net to, in port order: none for
// ground, a `.global` name, or a port past the nodes of the X line.
std::vector<std::uint32_t> ports_above(const Database& db, const ChainLevel& level,
                                       std::uint32_t key) {
    std::vector<std::uint32_t> keys;
    const DefNets nets(db, level.at.def());
    if (!level.x.is_set() || key == kGroundKey || nets.is_global(key)) return keys;
    const Def& holder = db.def(level.x.holder);
    const View<Sym> nodes = holder.pins_of(holder.elements[level.x.elem]);
    const DefNets above(db, level.x.holder);
    for (const std::size_t port : nets.ports_on(key)) {
        if (port < nodes.size()) keys.push_back(above.key(nodes[port]));
    }
    return keys;
}

Parasitics hit_parasitics(const std::vector<ChainLevel>& levels, Hit& hit) {
    const DspfBlocks& blocks = *hit.blocks;
    const string& name = blocks.nets[hit.block].name;
    const string& scope = levels[hit.owner].at.path;
    const string at = scope.empty() ? "the top level" : ticked(scope);
    string note;
    if (hit.via == Via::Ports) {
        note = ticked(blocks.file) + " has this net as its `*|NET " + name + "` block at " + at +
               ": the ports of the instances on the path join this net to that one, and a net "
               "that crosses levels has one block, under its top-most name";
    } else {
        note = ticked(blocks.file) + " names this net " + ticked(name) + ", a path below " + at +
               " (the divider is " + ticked(blocks.divider()) +
               "): its `*|NET` block is matched through the instances of the path";
    }
    Parasitics p = std::move(hit.parasitics);
    p.caveats.insert(p.caveats.begin(), std::move(note));
    p.from_other_level = true;
    p.dspf_net = name;
    p.dspf_scope = scope;
    return p;
}

} // namespace

bool parasitics_above(const Database& db, const std::vector<ChainLevel>& levels,
                      std::uint32_t key, Parasitics& parasitics) {
    if ((db.sim_dspf.empty() && db.included_dspf.empty()) || levels.empty()) return false;
    const std::size_t asked = levels.size() - 1;
    std::vector<std::uint32_t> keys = {key};
    for (std::size_t level = asked;; --level) {
        for (const std::uint32_t k : keys) {
            Hit hit;
            // the own block of the level asked is `net_parasitics`
            const Via via = level == asked ? Via::PathBelow : Via::Ports;
            if ((level != asked && own_block(db, levels, level, k, hit)) ||
                block_below_scopes(db, levels, level, k, via, hit)) {
                parasitics = hit_parasitics(levels, hit);
                return true;
            }
        }
        if (level == 0) return false;
        std::vector<std::uint32_t> above;
        for (const std::uint32_t k : keys) {
            for (const std::uint32_t up : ports_above(db, levels[level], k)) {
                if (std::find(above.begin(), above.end(), up) == above.end()) above.push_back(up);
            }
        }
        if (above.empty()) return false;
        keys = std::move(above);
    }
}

} // namespace spice::query::old::dspf
