// The DSPF files of a loaded netlist: those it includes (included.h) and
// those of `.option sim_dspf` (back_annotated.h). Each file is read once, on
// first use; what an answer needs of its lines is then a lookup, once the
// file is checked to be the one that the load read.
#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "dspf/back_annotated.h"
#include "dspf/included.h"
#include "spice/levels.h"
#include "spice/netlist.h"
#include "text/name_set.h"

namespace spice::dspf {

class DspfFiles {
  public:
    // `netlist` and `top` must outlive this. `root`: where instance paths
    // start (null: the top level). `supplied`: the files that the parser read
    // without their parasitic lines (IncludedReads::take); an included DSPF
    // that is not there is read here, on first use.
    DspfFiles(const Netlist& netlist, const TopLevel& top, const SubcktDef* root,
              std::vector<std::pair<std::string, IncludedRead>> supplied);

    // The DSPF files that the first run includes, each once, in netlist order
    const std::vector<IncludedFile>& included_files();
    // Their blocks by definition (attach_included)
    const std::vector<IncludedDspf>& included();
    // Of `def` (null: the top level), in load order. The first gives the nets
    // of the definition (logical.h); the parasitic lines are of all.
    std::vector<const IncludedDspf*> included_in(const SubcktDef* def);

    // The first included DSPF of `def` that flattens the levels `prefix`
    // (lower case, ending with its divider): a prefix of the names of its
    // parasitic lines, or of the element names, nodes and ports of `def`
    const IncludedDspf* flattening(const SubcktDef* def, std::string_view prefix);

    // Read on first use and held; null with `error` when the file is not the
    // one that the load read (its size or modification time, checked at each
    // call), or cannot be read
    const ParasiticLines* parasitics(const IncludedFile& file, ReadError& error);

    // The first parasitic line named `name` (any letter case) of the included
    // DSPFs of `def`, in load order; null when none. False when a file cannot
    // be read again (`error`).
    bool parasitic_named(const SubcktDef* def, std::string_view name, const IncludedDspf*& dspf,
                         const ParasiticLine*& line, ReadError& error);

    // `.option sim_dspf`, in the order of the options
    const std::vector<BackAnnotated>& back_annotated();

  private:
    struct Lines {
        bool read = false;
        ReadError error;
        ParasiticLines lines;

        bool failed() const { return error.changed || !error.message.empty(); }
    };

    const Netlist& netlist_;
    const TopLevel& top_;
    const SubcktDef* root_;
    std::vector<std::pair<std::string, IncludedRead>> supplied_;
    bool files_read_ = false;
    std::vector<IncludedFile> files_;
    bool attached_ = false;
    std::vector<IncludedDspf> included_;
    std::unordered_map<const IncludedFile*, Lines> lines_;
    std::unordered_map<const SubcktDef*, NameSet> model_prefixes_;
    bool back_annotated_read_ = false;
    std::vector<BackAnnotated> back_annotated_;
};

} // namespace spice::dspf
