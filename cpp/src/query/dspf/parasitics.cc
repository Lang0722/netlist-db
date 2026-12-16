#include "query/dspf/parasitics.h"

#include <algorithm>

#include "query/dspf/diags.h"
#include "query/dspf/format/scanner.h"
#include "query/show.h"

namespace spice::query::dspf {

namespace {

using std::string;
using std::to_string;

// What HSPICE writes for the block `name` with the parasitics `p` that it
// does not expand, because a `*|I` record of it names an element that is
// not there: none of its R and C, and the total capacitance of its
// `*|NET` line as one capacitor (kit `scripts/hspice_kit/dspf_hier`:
// `hier_missing_instance`, `hier_missing_device`, `flat_missing_device`,
// and `hier_lumpcap_ac` for the capacitor).
void set_not_expanded(Parasitics& p, const string& name) {
    p.r_count = 0;
    p.has_r_sum = true;
    p.r_sum = 0;
    p.c_count = p.has_total_cap ? 1 : 0;
    p.has_c_sum = p.has_total_cap;
    p.c_sum = p.total_cap;
    p.caveats = {
        "HSPICE does not expand the `*|NET " + name + "` block of " + ticked(p.file) +
        ": a `*|I` record of it names an element that is not there (HSPICE: \"netlist missing "
        "instance\"; diagnostics `dspf_path_instance_missing`, `dspf_device_missing`). The net "
        "gets none of the R and C of the block, only the total capacitance of its `*|NET` line "
        "as one capacitor"};
}

// The row of the summary of the file with the blocks `blocks`, which
// gives parasitics to the definition `def`
DspfFile summary_row(const Database& db, const DspfBlocks& blocks, DefId def) {
    DspfFile row;
    row.file = blocks.file;
    if (def != kRoot) row.subckt = def_name(db, def);
    row.nets = blocks.nets.size();
    const RcCounts counts = blocks.counts();
    row.resistors = counts.resistors;
    row.capacitors = counts.capacitors;
    return row;
}

// The scopes of `target`, in a sentence
string target_text(const Database& db, const Target& target) {
    if (target.kind == Target::Kind::Def) {
        return "every instance of " + ticked(def_name(db, target.def));
    }
    return target.path.empty() ? "the top level" : "the instance " + ticked(target.path);
}

} // namespace

Parasitics block_parasitics(const DspfBlocks& blocks, std::uint32_t block) {
    const DspfNet& net = blocks.nets[block];
    Parasitics p;
    p.file = blocks.file;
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
        p.caveats.push_back(to_string(unread) + " parasitic value" + plural(unread, "", "s") +
                            " of " + ticked(net.name) + " " + plural(unread, "was", "were") +
                            " not read as a number (a parameter name, an expression, or a value "
                            "on a `+` line): the sum of " +
                            of + " is not given");
    }
    if (net.unchecked) {
        string caveat = "the `*|NET " + net.name + "` block is larger than the " +
                        to_string(kBlockLimit >> 20) +
                        " MiB that the loader holds for one block: its R and C lines were "
                        "counted as parasitics without checking that they connect to the net "
                        "(diagnostic `dspf_block_too_large`)";
        if (net.records_past_limit > 0) caveat += past_limit_records(net.records_past_limit, 1);
        p.caveats.push_back(std::move(caveat));
    }
    return p;
}

Parasitics block_parasitics(const BackAnnotatedDspf& dspf, std::uint32_t block) {
    Parasitics p = block_parasitics(dspf.blocks, block);
    const std::vector<std::uint32_t>& not_expanded = dspf.fit.not_expanded;
    if (std::binary_search(not_expanded.begin(), not_expanded.end(), block)) {
        set_not_expanded(p, dspf.blocks.nets[block].name);
    }
    if (!dspf.rail) {
        p.caveats.push_back(
            "the numbers are those of the file: in a DC-only deck HSPICE skips each net as a "
            "power rail net, and expands no parasitics, unless `.option sim_dspf_rail=on` is set "
            "(golden `dspf_backannot`); other analyses were not probed");
    }
    return p;
}

bool net_parasitics(const Database& db, std::string_view path, DefId def, std::uint32_t key,
                    Parasitics& parasitics) {
    std::uint32_t block = 0;
    for (const IncludedDspf& dspf : db.included_dspf) {
        if (dspf.def != def || !dspf.blocks.by_name.find(key, block)) continue;
        parasitics = block_parasitics(dspf.blocks, block);
        return true;
    }
    for (const BackAnnotatedDspf& dspf : db.sim_dspf) {
        if (!dspf.target.matches(path, def) || !dspf.blocks.by_name.find(key, block)) continue;
        parasitics = block_parasitics(dspf, block);
        return true;
    }
    return false;
}

bool def_parasitics(const Database& db, DefId def, DefParasitics& parasitics) {
    const IncludedDspf* dspf = included_dspf(db, def);
    if (dspf == nullptr) return false;
    const RcCounts counts = dspf->blocks.counts();
    parasitics.nets = dspf->blocks.nets.size();
    parasitics.resistors = counts.resistors;
    parasitics.capacitors = counts.capacitors;
    return true;
}

std::vector<DspfFile> dspf_files(const Database& db) {
    std::vector<DspfFile> files;
    for (const IncludedDspf& dspf : db.included_dspf) {
        DspfFile row = summary_row(db, dspf.blocks, dspf.def);
        row.mode = "included";
        files.push_back(std::move(row));
    }
    for (const BackAnnotatedDspf& dspf : db.sim_dspf) {
        DspfFile row = summary_row(db, dspf.blocks, dspf.target.def);
        row.mode = "sim_dspf";
        row.scope = dspf.scope;
        row.unmatched_nets = dspf.fit.unmatched;
        row.nets_below = dspf.fit.below.size();
        row.nets_not_expanded = dspf.fit.not_expanded.size();
        // a flat file that fits says nothing of its pins
        row.instance_pins = DspfPins{dspf.fit.pins.records, dspf.fit.pins.resolved};
        row.has_instance_pins =
            dspf.fit.hierarchical || dspf.fit.pins.resolved < dspf.fit.pins.records;
        files.push_back(std::move(row));
    }
    return files;
}

std::vector<string> below_scope_caveats(const Database& db, DefId def) {
    std::vector<string> caveats;
    for (const BackAnnotatedDspf& dspf : db.sim_dspf) {
        std::vector<const PathBelow*> reached;
        std::size_t blocks = 0;
        for (const PathBelow& instance : dspf.fit.below.instances()) {
            if (instance.def != def) continue;
            reached.push_back(&instance);
            blocks += instance.blocks;
        }
        const std::size_t count = reached.size();
        if (count == 0) continue;
        const string shown =
            first_names(count, [&](std::size_t k) { return ticked(reached[k]->path); });
        const string name = ticked(def_name(db, def));
        caveats.push_back(
            "`.option sim_dspf` file " + ticked(dspf.blocks.file) + " names " + to_string(count) +
            " instance" + plural(count, "", "s") + " of " + name + " below " +
            target_text(db, dspf.target) + " (" + shown + "), and " + to_string(blocks) +
            " `*|NET` block" + plural(blocks, "", "s") + " of " + plural(count, "its", "their") +
            " own nets: `net_info` gives parasitics to " +
            plural(count, "that instance", "those instances") +
            " only (a port net that is joined to a net above gets the block of that net), and an "
            "instance of " +
            name +
            " elsewhere has none (not probed in HSPICE); `parasitics` counts the included DSPF "
            "files only");
    }
    return caveats;
}

} // namespace spice::query::dspf
