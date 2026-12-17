// The DSPF files of a loaded deck. Rules measured on HSPICE: golden/NOTES.md,
// "DSPF" and "Hierarchical DSPF names".
//
// Two ways in: included as netlist text (golden `dspf_included`; included/),
// where the load drops the parasitic R and C lines of the `*|NET` blocks; or
// `.option sim_dspf="[scope] file"` (golden `dspf_backannot`;
// back_annotated/), where only the blocks are read, to give parasitics to
// the nets of the scope. The load keeps each block's summary (`DspfNet`),
// not its lines; the answers that need lines read the file again
// (reread.h), checking that it is the one the load read.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "dspf/format/source.h"
#include "query/old/dspf/fit.h"
#include "query/old/ids.h"
#include "text/flat_map.h"

namespace spice::query::old {

struct Database; // model.h includes this file

} // namespace spice::query::old

namespace spice::query::old::dspf {

// The DSPF reader of the engine (src/dspf), until these answers move to it
using namespace spice::dspf;

struct RcCounts {
    std::uint64_t resistors = 0;
    std::uint64_t capacitors = 0;
};

struct DspfBlocks {
    std::string file;                                  // as the deck names it
    std::shared_ptr<const spice::dspf::Source> source; // the file, to read its blocks again
    std::vector<DspfNet> nets;
    FlatMap by_name; // block-name net key -> first index in `nets`

    DspfBlocks() = default;
    DspfBlocks(std::string file, std::shared_ptr<const spice::dspf::Source> source,
               std::vector<DspfNet> nets);

    // `*|DIVIDER`
    const std::string& divider() const { return source->facts.chars.divider; }
    RcCounts counts() const;
};

// A DSPF included as the netlist of one definition. A file included in two
// definitions gives its blocks to both.
struct IncludedDspf {
    DspfBlocks blocks;
    DefId def;
    std::uint32_t file = 0; // in `Database::files`
    FlatMap by_node;        // node net key -> first block that names it
    // The later blocks of a node in more than one block (few: a node that
    // `.connect` names leads to all its blocks, logical.h)
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> later_blocks;

    IncludedDspf(DspfBlocks blocks, DefId def, std::uint32_t file);
};

// The first included DSPF of `def` in load order, or null. With several,
// the nets come from the first; the parasitic lines from all (reread.h).
const IncludedDspf* included_dspf(const Database& db, DefId def);

// The scopes whose nets get the parasitics of a back-annotated DSPF
struct Target {
    enum class Kind : std::uint8_t {
        Def,      // every instance of the definition `def`
        Instance, // the instance `path`, whose definition is `def`
    };
    Kind kind = Kind::Instance;
    std::string path; // Instance: in lower case (empty: the root)
    DefId def;

    bool matches(std::string_view scope_path, DefId scope_def) const {
        return kind == Kind::Def ? def == scope_def : path == scope_path;
    }
};

// How the names of a back-annotated DSPF fit the netlist
struct FitSummary {
    std::size_t unmatched = 0; // the blocks that name no net of the target
    BlocksBelow below;         // the blocks that name a net below the scope
    PinCounts pins;            // how the `*|I` records fit
    bool hierarchical = false; // a name holds the divider
    // Sorted: a `*|I` record of each names a missing element.
    std::vector<std::uint32_t> not_expanded;
};

// A DSPF of `.option sim_dspf`
struct BackAnnotatedDspf {
    DspfBlocks blocks;
    std::string scope; // the scope of the option, as written; empty: none
    Target target;
    bool rail = false; // the deck sets `.option sim_dspf_rail=on`
    FitSummary fit;
};

} // namespace spice::query::old::dspf
