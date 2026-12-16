// The DSPF files of a loaded deck (the section "DSPF" of
// `golden/NOTES.md`).
//
// A DSPF comes into a deck in one of two ways:
// 1. Included (golden `dspf_included`): the DSPF is the deck, or a file
//    of it, read as netlist text (HSPICE reads its `*|` lines as
//    comments).
// 2. `.option sim_dspf="[scope] file"` (golden `dspf_backannot`): the
//    pre-layout netlist gives the nets, and only the `*|NET` blocks of the
//    file are read, to give parasitics to the nets of the scope
//    (back_annotated/attach.h). The scope is an instance name, also with
//    the `X` of the name left out (`top` for `xtop`), else a subckt name
//    (every instance of it). With no scope: the top level.
//
// The load holds, of each file, its blocks (`DspfBlocks`): of each block
// what format/source.h says (`DspfNet`), not its lines. So the memory
// follows the blocks, not the parasitic lines. The format itself, and the
// two passes that read a file, are in format/.
//
// The names of a `.option sim_dspf` file below its scope
// (back_annotated/names.h). HSPICE P-2019.06 ran the decks of the kit
// `scripts/hspice_kit/dspf_hier`:
// - A `*|NET` name that is a net of the definition of the scope (a pin or
//   a port) is that net, as written. Else, when it holds the divider, it
//   is a path: instance names, then a net (`XB0/XI1/mid`), found from the
//   scope through the X lines (paths/below.h), in any letter case. The
//   block then belongs to the net of that instance, below every instance
//   of the scope.
// - A net asked at a level that has no block of it gets the block of the
//   net above that the ports of the instances on the path join it to: a
//   net that crosses levels has one block, under its top-most name
//   (lookup.h).
// - Each `*|I` record names an element below the scope: an instance path,
//   then the element. A record whose path names no element stops the
//   expansion of its block, as in HSPICE: the net gets none of the R and
//   C of the block, only the total capacitance of its `*|NET` line as one
//   capacitor.
// - What does not resolve is reported by reason, one diagnostic for each
//   file and reason (diags.h).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "query/dspf/fit.h"
#include "query/dspf/format/source.h"
#include "query/flat_map.h"
#include "query/ids.h"

namespace spice::query::dspf {

// The numbers of parasitic R and C (of a file, of a definition)
struct RcCounts {
    std::uint64_t resistors = 0;
    std::uint64_t capacitors = 0;
};

// The blocks of one DSPF file that the load holds
struct DspfBlocks {
    std::string file;                     // as the deck names it
    std::shared_ptr<const Source> source; // the file, to read its blocks again
    std::vector<DspfNet> nets;
    // By the net key of a block name: its index in `nets` (the first
    // block of the name)
    FlatMap by_name;

    DspfBlocks() = default;
    DspfBlocks(std::string file, std::shared_ptr<const Source> source, std::vector<DspfNet> nets);

    // `*|DIVIDER`: the character between the levels of a name
    const std::string& divider() const { return source->facts.chars.divider; }
    // The numbers of its parasitic R and C
    RcCounts counts() const;
};

// The scopes whose nets get the parasitics of a back-annotated DSPF
struct Target {
    enum class Kind : std::uint8_t {
        Def,      // every instance of the definition `def`
        Instance, // the instance `path`, whose definition is `def`
    };
    Kind kind = Kind::Instance;
    std::string path; // Instance: in lower case (empty: the root)
    DefId def;

    // Whether the scope `scope_path` with the definition `scope_def` is
    // one of the target
    bool matches(std::string_view scope_path, DefId scope_def) const {
        return kind == Kind::Def ? def == scope_def : path == scope_path;
    }
};

// How the names of a back-annotated DSPF fit the netlist, for the summary
// and the lookup below the scope
struct FitSummary {
    std::size_t unmatched = 0; // the blocks that name no net of the target
    BlocksBelow below;         // the blocks that name a net below the scope
    PinCounts pins;            // how the `*|I` records fit
    bool hierarchical = false; // a name holds the divider
    // The blocks that HSPICE does not expand, sorted: a `*|I` record of
    // each names an element that is not there.
    std::vector<std::uint32_t> not_expanded;
};

// A DSPF of `.option sim_dspf`: its blocks give parasitics to the nets of
// its scope.
struct BackAnnotatedDspf {
    DspfBlocks blocks;
    std::string scope; // the scope of the option, as written; empty: none
    Target target;
    bool rail = false; // the deck sets `.option sim_dspf_rail=on`
    FitSummary fit;
};

} // namespace spice::query::dspf
