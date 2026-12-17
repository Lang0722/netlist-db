#include "query/old/dspf/diags.h"

#include "dspf/format/scanner.h"
#include "query/old/show.h"

namespace spice::query::old::dspf {

namespace {

using std::string;
using std::to_string;

// What HSPICE does with a `*|I` record whose path names no element (kit
// `scripts/hspice_kit/dspf_hier`: `hier_missing_instance`,
// `hier_missing_device`, `flat_missing_device`, `hier_lumpcap_ac`)
constexpr const char* kNotExpanded =
    "HSPICE does not expand the `*|NET` block that holds such a record (HSPICE: \"netlist "
    "missing instance\"): its net gets none of the R and C of the block, only the total "
    "capacitance of its `*|NET` line as one capacitor";

// `3 `*|NET` blocks and 1 `*|I` record`
string counted(const Misses& m) {
    const string blocks = to_string(m.blocks) + " `*|NET` block" + plural(m.blocks, "", "s");
    const string records = to_string(m.records) + " `*|I` record" + plural(m.records, "", "s");
    if (m.records == 0) return blocks;
    if (m.blocks == 0) return records;
    return blocks + " and " + records;
}

// Adds the diagnostic of the names `m` that do not resolve for `reason`.
void reason_diag(Reason reason, const Misses& m, const FitPlace& place, std::vector<Diag>& diags) {
    const std::size_t total = m.blocks + m.records;
    if (total == 0) return;
    const string name = string("name") + plural(total, "s", "");
    const char* code = "";
    string verb;
    string after;
    switch (reason) {
    case Reason::InstanceMissing:
        code = "dspf_path_instance_missing";
        verb = name + " a path through an instance that " + ticked(place.scope) +
               " does not have below it";
        if (m.records == 0) {
            after = ": they give no parasitics";
        } else if (m.blocks == 0) {
            after = string(": ") + kNotExpanded;
        } else {
            after = string(": the blocks give no parasitics, and ") + kNotExpanded;
        }
        break;
    case Reason::NetMissing:
        code = "dspf_path_net_missing";
        verb = name + " a net that the instance at the end of the path does not have";
        after = ": they give no parasitics";
        break;
    case Reason::DeviceMissing:
        code = "dspf_device_missing";
        verb = name + " an element that is not in the instance of the path";
        after = string(": ") + kNotExpanded;
        break;
    case Reason::PinUnknown:
        code = "dspf_pin_unknown";
        verb = name + " a pin that is no terminal of the element (HSPICE's default terminal "
                      "names of `.option BA_TERMINAL`, or a port of an `X` line)";
        after = ": the pins are not matched. HSPICE expands the net all the same, with no "
                "message";
        break;
    }
    const string names = first_names(total, [&](std::size_t k) { return m.examples[k]; });
    diags.push_back(diag(Level::Warning, code,
                         counted(m) + " of " + ticked(place.file) + " " + verb + ": " + names +
                             after,
                         place.loc));
}

} // namespace

string past_limit_records(std::uint32_t count, std::size_t blocks) {
    return "; " + to_string(count) + " of " + plural(blocks, "its", "their") +
           " `*|P`, `*|I` and `*|S` records came past that size and " +
           plural(count, "was", "were") +
           " counted, not read: the loader does not know the nodes that " +
           plural(count, "it names", "they name") + ", and does not match " +
           plural(count, "it", "them") + " to pins";
}

void fit_diags(const NameFit& fit, const FitPlace& place, std::vector<Diag>& diags) {
    for (std::size_t r = 0; r < kReasons; ++r) {
        reason_diag(static_cast<Reason>(r), fit.misses[r], place, diags);
    }
}

void too_large_diag(const std::vector<const DspfNet*>& big, LocIdx loc, std::vector<Diag>& diags) {
    const std::size_t n = big.size();
    if (n == 0) return;
    std::uint64_t past = 0;
    for (const DspfNet* net : big) past += net->records_past_limit;
    const string shown = first_names(n, [&](std::size_t k) { return ticked(big[k]->name); });
    string message = to_string(n) + " `*|NET` block" + plural(n, "", "s") + " of this DSPF " +
                     plural(n, "is", "are") + " larger than the " +
                     to_string(kBlockLimit >> 20) + " MiB that the loader holds for one block (" +
                     shown + "): " + plural(n, "its", "their") +
                     " R and C lines were counted as parasitics without checking that they "
                     "connect to the net, so a device line in " +
                     plural(n, "it", "them") + " counts as a parasitic, and " +
                     plural(n, "its", "their") + " lines are not listed by the physical view";
    if (past > 0) {
        const std::uint64_t most = UINT32_MAX;
        message += past_limit_records(static_cast<std::uint32_t>(past < most ? past : most), n);
    }
    diags.push_back(diag(Level::Warning, "dspf_block_too_large", std::move(message), loc));
}

void stray_diag(std::size_t count, LocIdx first, std::vector<Diag>& diags) {
    if (count == 0) return;
    diags.push_back(diag(Level::Warning, "dspf_device_in_block",
                         to_string(count) + " R or C line" + plural(count, "", "s") +
                             " after a `*|NET` block of this DSPF " + plural(count, "does", "do") +
                             " not connect to the nodes of the block: " +
                             plural(count, "it is", "they are") + " read as " +
                             plural(count, "a device", "devices") +
                             " of the netlist, not as parasitics (an instance section with no "
                             "`* Instance Section` line before it)",
                         first));
}

void unmatched_diag(const std::vector<string>& unmatched, std::size_t blocks,
                    const FitPlace& place, std::vector<Diag>& diags) {
    const std::size_t n = unmatched.size();
    if (n == 0) return;
    const string shown = first_names(n, [&](std::size_t k) { return ticked(unmatched[k]); });
    diags.push_back(diag(Level::Warning, "dspf_net_unmatched",
                         to_string(n) + " of the " + to_string(blocks) + " `*|NET` blocks of " +
                             ticked(place.file) + " name no net of " + ticked(place.scope) +
                             " (" + shown +
                             "): they give no parasitics (HSPICE: \"no match for net\")",
                         place.loc));
}

Diag file_missing(std::string_view file, std::string_view path, LocIdx loc) {
    return diag(Level::Warning, "dspf_file_missing",
                "`.option sim_dspf` names " + ticked(file) + ", which cannot be read (looked for " +
                    ticked(path) + "): its parasitics are not given",
                loc);
}

Diag read_failed(std::string_view file, const ReadError& error, LocIdx loc) {
    return diag(Level::Warning, "dspf_read_failed",
                "`.option sim_dspf` file " + ticked(file) + " was not read to its end (" +
                    error.text() + "): its parasitics are not given" +
                    (error.changed ? "; load the deck again" : ""),
                loc);
}

Diag scope_unknown(std::string_view scope, std::string_view file, LocIdx loc) {
    return diag(Level::Warning, "dspf_scope_unknown",
                "`.option sim_dspf` scope " + ticked(scope) +
                    " names no subckt and no instance (HSPICE: \"Wrong instance or subckt "
                    "name\"): the parasitics of " +
                    ticked(file) + " are not given",
                loc);
}

} // namespace spice::query::old::dspf
