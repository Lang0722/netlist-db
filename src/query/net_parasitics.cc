// The parasitics of a net: its own block, or a block of another level.
#include "query/net_parasitics.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "query/show.h"

namespace spice::query {

namespace {

using std::string;

Parasitics block_parasitics(const string& file, const dspf::DspfNet& net) {
    Parasitics p;
    p.file = file;
    p.has_total_cap = net.has_total_cap;
    p.total_cap = net.total_cap;
    p.r_count = net.r.count;
    p.has_r_sum = net.r.unread == 0;
    p.r_sum = net.r.sum;
    p.c_count = net.c.count;
    p.has_c_sum = net.c.unread == 0;
    p.c_sum = net.c.sum;
    p.pins = net.pins;
    const std::uint64_t unread = net.r.unread + net.c.unread;
    if (unread > 0) {
        const char* of = "the resistors and of the capacitors";
        if (net.r.unread == 0) of = "the capacitors";
        if (net.c.unread == 0) of = "the resistors";
        p.caveats.push_back(std::to_string(unread) + " parasitic value" + plural(unread, "", "s") +
                            " of " + ticked(net.name) + " " + plural(unread, "was", "were") +
                            " not read as a number (a parameter name, an expression, or a value "
                            "on a `+` line): the sum of " +
                            of + " is not given");
    }
    if (net.unchecked) {
        string caveat = "the `*|NET " + net.name + "` block is larger than the " +
                        std::to_string(dspf::kBlockLimit >> 20) +
                        " MiB that the loader holds for one block: its R and C lines were "
                        "counted as parasitics without checking that they connect to the net "
                        "(diagnostic `dspf_block_too_large`)";
        const std::uint32_t past = net.records_past_limit;
        if (past > 0) {
            caveat += "; " + std::to_string(past) +
                      " of its `*|P`, `*|I` and `*|S` records came past that size and " +
                      plural(past, "was", "were") +
                      " counted, not read: the loader does not know the nodes that " +
                      plural(past, "it names", "they name") + ", and does not match " +
                      plural(past, "it", "them") + " to pins";
        }
        p.caveats.push_back(std::move(caveat));
    }
    return p;
}

Parasitics included_parasitics(const dspf::IncludedDspf& dspf, std::uint32_t block) {
    return block_parasitics(dspf.file().file->path, dspf.block(block).net);
}

// A block that HSPICE does not expand gets none of its R and C, only its
// total capacitance as one capacitor (kit `dspf_hier`:
// `hier_missing_instance`, `hier_missing_device`, `flat_missing_device`,
// `hier_lumpcap_ac`).
Parasitics back_annotated_parasitics(const dspf::BackAnnotated& file, std::uint32_t block) {
    const dspf::DspfNet& net = file.blocks[block];
    Parasitics p = block_parasitics(file.option.file, net);
    const std::vector<std::uint32_t>& not_expanded = file.not_expanded;
    if (std::binary_search(not_expanded.begin(), not_expanded.end(), block)) {
        p.r_count = 0;
        p.has_r_sum = true;
        p.r_sum = 0;
        p.c_count = p.has_total_cap ? 1 : 0;
        p.has_c_sum = p.has_total_cap;
        p.c_sum = p.total_cap;
        p.caveats = {
            "HSPICE does not expand the `*|NET " + net.name + "` block of " + ticked(p.file) +
            ": a `*|I` record of it names an element that is not there (HSPICE: \"netlist "
            "missing instance\"; diagnostics `dspf_path_instance_missing`, "
            "`dspf_device_missing`). The net gets none of the R and C of the block, only the "
            "total capacitance of its `*|NET` line as one capacitor"};
    }
    if (!file.rail) {
        p.caveats.push_back(
            "the numbers are those of the file: in a DC-only deck HSPICE skips each net as a "
            "power rail net, and expands no parasitics, unless `.option sim_dspf_rail=on` is set "
            "(golden `dspf_backannot`); other analyses were not probed");
    }
    return p;
}

bool targets(const dspf::BackAnnotated& file, const NetInstance& at) {
    if (file.status != dspf::BackAnnotated::Status::Read) return false;
    if (file.target.kind == dspf::Target::Kind::Def) return file.target.def == at.def;
    return file.target.path == at.name;
}

// The `.option sim_dspf` file of the scope of `at` with a block of the net
// `key`, and that block; null when none
const dspf::BackAnnotated* scope_file(NetQuestion& question, const NetInstance& at,
                                      const string& key, std::uint32_t& block) {
    for (const dspf::BackAnnotated& file : question.dspf().back_annotated()) {
        if (targets(file, at) && file.block_of("", key, block)) return &file;
    }
    return nullptr;
}

// How the net asked reaches a block found at another level
enum class Via : std::uint8_t {
    PathBelow, // the block names it by its path below a scope above it
    Ports,     // ports join it to the net of the block, at a level above
};

struct Hit {
    Parasitics parasitics;
    string name;    // of the block
    string divider; // of its file
    std::size_t owner = 0; // the level whose scope owns the block
    Via via = Via::Ports;
};

// The block of the net `key` of level `level` itself: of its logical net in
// an included DSPF, else of a `.option sim_dspf` file of its scope
bool own_block(NetQuestion& question, const NetChain& chain, std::size_t level,
               const string& key, Hit& hit) {
    const NetInstance& at = chain.levels[level];
    const InstanceView view(question, at);
    const dspf::LogicalNet net = view.logical_net(key);
    std::uint32_t block = 0;
    if (net.dspf != nullptr) {
        hit.parasitics = included_parasitics(*net.dspf, net.block);
        hit.name = net.dspf->block(net.block).net.name;
    } else if (const dspf::BackAnnotated* file = scope_file(question, at, key, block)) {
        hit.parasitics = back_annotated_parasitics(*file, block);
        hit.name = file->blocks[block].name;
    } else {
        return false;
    }
    hit.owner = level;
    hit.via = Via::Ports;
    return true;
}

// A block that a `.option sim_dspf` file names by its path below a scope
// above `level`, the nearest scope first
bool block_below_scopes(NetQuestion& question, const NetChain& chain, std::size_t level,
                        const string& key, Via via, Hit& hit) {
    const string& here = chain.levels[level].name;
    for (std::size_t owner = level; owner-- > 0;) {
        const NetInstance& at = chain.levels[owner];
        if (!at.name.empty() && here.size() <= at.name.size()) return false;
        const string below = at.name.empty() ? here : here.substr(at.name.size() + 1);
        for (const dspf::BackAnnotated& file : question.dspf().back_annotated()) {
            std::uint32_t block = 0;
            if (!targets(file, at) || !file.block_of(below, key, block)) continue;
            hit.parasitics = back_annotated_parasitics(file, block);
            hit.name = file.blocks[block].name;
            hit.divider = file.source.facts.chars.divider;
            hit.owner = owner;
            hit.via = via;
            return true;
        }
    }
    return false;
}

// The parent's nets that the ports join the net `key` of level `level` to,
// in port order: none for ground or a `.global` net
std::vector<string> ports_above(NetQuestion& question, const NetChain& chain, std::size_t level,
                                const string& key) {
    std::vector<string> keys;
    const NetInstance& at = chain.levels[level];
    if (at.line == nullptr) return keys;
    const InstanceView view(question, at);
    if (is_shared(view.nets().kind(key))) return keys;
    const InstanceView above(question, chain.levels[level - 1]);
    const std::vector<Span>& nodes = at.line->subckt_call().nodes;
    for (const std::size_t port : view.nets().ports_on(key)) {
        if (port < nodes.size()) keys.push_back(above.nets().net_of(at.line->text(nodes[port])));
    }
    return keys;
}

Parasitics hit_parasitics(const NetChain& chain, Hit& hit) {
    const string& scope = chain.levels[hit.owner].name;
    const string at = scope.empty() ? "the top level" : ticked(scope);
    Parasitics p = std::move(hit.parasitics);
    string note;
    if (hit.via == Via::Ports) {
        note = ticked(p.file) + " has this net as its `*|NET " + hit.name + "` block at " + at +
               ": the ports of the instances on the path join this net to that one, and a net "
               "that crosses levels has one block, under its top-most name";
    } else {
        note = ticked(p.file) + " names this net " + ticked(hit.name) + ", a path below " + at +
               " (the divider is " + ticked(hit.divider) +
               "): its `*|NET` block is matched through the instances of the path";
    }
    p.caveats.insert(p.caveats.begin(), std::move(note));
    p.from_other_level = true;
    p.dspf_net = hit.name;
    p.dspf_scope = scope;
    return p;
}

bool parasitics_above(NetQuestion& question, const NetChain& chain, const string& key,
                      Parasitics& parasitics) {
    const std::size_t asked = chain.levels.size() - 1;
    std::vector<string> keys = {key};
    for (std::size_t level = asked;; --level) {
        for (const string& k : keys) {
            Hit hit;
            // the own block of the level asked is the net's own parasitics
            const Via via = level == asked ? Via::PathBelow : Via::Ports;
            if ((level != asked && own_block(question, chain, level, k, hit)) ||
                block_below_scopes(question, chain, level, k, via, hit)) {
                parasitics = hit_parasitics(chain, hit);
                return true;
            }
        }
        if (level == 0) return false;
        std::vector<string> above;
        for (const string& k : keys) {
            for (string& up : ports_above(question, chain, level, k)) {
                if (std::find(above.begin(), above.end(), up) == above.end()) {
                    above.push_back(std::move(up));
                }
            }
        }
        if (above.empty()) return false;
        keys = std::move(above);
    }
}

} // namespace

bool net_parasitics(NetQuestion& question, const NetChain& chain, const InstanceView& view,
                    const FoundNet& found, Parasitics& parasitics) {
    dspf::DspfFiles& files = question.dspf();
    if (files.included().empty() && files.back_annotated().empty()) return false;
    for (const dspf::IncludedDspf* dspf : view.all_dspf()) {
        std::uint32_t block = 0;
        if (!dspf->block_named(found.net.name, block)) continue;
        parasitics = included_parasitics(*dspf, block);
        return true;
    }
    std::uint32_t block = 0;
    if (const dspf::BackAnnotated* file = scope_file(question, view.instance(), found.key, block)) {
        parasitics = back_annotated_parasitics(*file, block);
        return true;
    }
    return parasitics_above(question, chain, found.key, parasitics);
}

} // namespace spice::query
