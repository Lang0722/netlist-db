// The DSPF files of `.option sim_dspf="[scope] file"` (golden `dspf_backannot`;
// golden/NOTES.md, "DSPF" and "Hierarchical DSPF names", kit `dspf_hier`):
// only their blocks are read, to give parasitics to the nets of the scope.
//   - The file is found next to the file of the `.option` line.
//   - The scope is an instance path first (`/` read as `.`), and one name also
//     names the instance with an `X` in front of it (`hier_scope_x_dropped`);
//     else a definition, every instance of which gets the parasitics
//     (`flat_scope_def`); no scope is the root.
//   - A `*|NET` name that is a net of the scope stays that net; else a name
//     with the divider is a net of an instance below the scope
//     (`hier_one_level`), matched in any letter case (`hier_case`).
//   - A `*|I` record whose path names no element stops the expansion of its
//     block (`hier_missing_instance`, `hier_device_letter`); a pin that names
//     no terminal changes nothing (`hier_pin_unknown`).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "dspf/format/source.h"
#include "spice/levels.h"
#include "spice/netlist.h"

namespace spice::dspf {

// One `.option sim_dspf`: one word is the file; two are the scope, then the file
struct SimDspfOption {
    std::string file;  // as written
    std::string scope; // as written; empty: none
    const SourceFile* in = nullptr;
    Pos pos; // of the option's name
};

// The scope whose nets get the parasitics
struct Target {
    enum class Kind : std::uint8_t {
        Def,      // every instance of `def`
        Instance, // the instance `path`, of `def`
    };
    Kind kind = Kind::Instance;
    std::string path;               // Instance: in lower case, `.` between names (empty: the root)
    const SubcktDef* def = nullptr; // null: the top level
};

// Where a name of the file stops below the scope
struct NameMiss {
    enum class Why : std::uint8_t {
        NoElement,   // the instance has no element of the name
        NotInstance, // `line`, a device, is in the middle of the path
        Unbound,     // `line`, an X line, makes no instance
    };
    Why why = Why::NoElement;
    std::size_t start = 0; // of the name in the written path
    std::size_t end = 0;
    std::string at; // the instance it was looked for in, as `Target::path` (empty: the scope)
    const SubcktDef* def = nullptr; // of that instance (null: the top level)
    const ElementLine* line = nullptr;
};

// How the name of a `*|NET` block fits the scope
struct BlockFit {
    enum class Kind : std::uint8_t {
        Net,             // a net of the scope
        Below,           // the net `name.substr(net_at)` of the instance `instance`
        Unmatched,       // no net of the scope, and no divider
        InstanceMissing, // the part before the last divider names no instance: `misses[miss]`
        NetMissing,      // the instance `instance` has no net `name.substr(net_at)`
    };
    Kind kind = Kind::Net;
    std::uint32_t instance = 0; // Below, NetMissing: in `BackAnnotated::below`
    std::uint32_t net_at = 0;
    std::uint32_t miss = 0;
};

// An instance below the scope that a name of the file reaches
struct InstanceBelow {
    std::string path; // below the scope, as `Target::path`
    const SubcktDef* def = nullptr;
};

// A `*|I` record that does not fit
struct RecordMiss {
    enum class Kind : std::uint8_t {
        InstanceMissing, // a name before the last one names no instance
        DeviceMissing,   // the instance has no element of the last name
        PinUnknown,      // the pin names no terminal of `line` (or port of its subckt)
    };
    Kind kind = Kind::DeviceMissing;
    std::uint32_t block = 0;
    std::string instance; // as written
    std::string pin;
    NameMiss miss;                       // InstanceMissing, DeviceMissing
    const ElementLine* line = nullptr;   // PinUnknown
    const SubcktDef* binds_to = nullptr; // PinUnknown of an X line: null when it binds to none
};

struct BackAnnotated {
    enum class Status : std::uint8_t {
        Read,
        FileMissing,  // no file at `path`
        ScopeUnknown, // the scope names no instance and no definition
        ReadFailed,   // `error`
    };
    SimDspfOption option;
    std::string path; // the file, next to the file of the option
    Status status = Status::Read;
    ReadError error;
    Target target;
    bool rail = false; // `.option sim_dspf_rail` is on

    Source source;
    std::vector<DspfNet> blocks; // in file order (`key` and `nodes` are not set)
    std::vector<BlockFit> fits;  // by block
    std::vector<NameMiss> misses;
    std::vector<InstanceBelow> below;      // in the order found
    std::size_t records = 0;               // `*|I` records
    std::size_t resolved = 0;              // of them, those whose element and pin fit
    std::vector<RecordMiss> record_misses; // in file order
    // The blocks with a record whose path names no element, in file order:
    // HSPICE does not expand them (golden `hier_missing_instance`).
    std::vector<std::uint32_t> not_expanded;
    bool hierarchical = false; // a name holds the divider

    // The first block of the net `net` (any letter case) of the instance
    // `instance` below the scope (empty: the scope itself, by block name)
    bool block_of(std::string_view instance, std::string_view net, std::uint32_t& block) const;

    std::unordered_map<std::string, std::uint32_t> by_net; // "instance net-key" -> first block
};

// The `.option sim_dspf` lines of the first run, each level before those
// inside it
std::vector<SimDspfOption> sim_dspf_options(const Netlist& netlist);

// The last `.option sim_dspf_rail` of the first run: on when it is a nonzero
// number or `on`, `1`, `yes` or `true`
bool sim_dspf_rail(const Netlist& netlist);

// Reads each file of `sim_dspf_options`. `root`: where the instance paths
// start (null: the top level).
std::vector<BackAnnotated> read_back_annotated(const Netlist& netlist, const TopLevel& top,
                                               const SubcktDef* root);

} // namespace spice::dspf
