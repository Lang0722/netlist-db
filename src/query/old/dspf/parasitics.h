// What the answers say of the DSPF files: the parasitics of a net
// (`net_info`), the files (`summary`), the caveats of a definition
// (`subckt_info`).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/old/model.h"

namespace spice::query::old::dspf {

Parasitics block_parasitics(const DspfBlocks& blocks, std::uint32_t block);

// With the caveat of the rail nets; for a block that HSPICE does not
// expand, what it writes instead.
Parasitics block_parasitics(const BackAnnotatedDspf& dspf, std::uint32_t block);

// False when no DSPF has a block of the net for that scope.
bool net_parasitics(const Database& db, std::string_view path, DefId def, std::uint32_t key,
                    Parasitics& parasitics);

// Of the included DSPF of `def`; false when it has none.
bool def_parasitics(const Database& db, DefId def, DefParasitics& parasitics);

// The included files, then those of `.option sim_dspf`
std::vector<DspfFile> dspf_files(const Database& db);

// For each back-annotated file whose names reach instances of `def` below
// its scope
std::vector<std::string> below_scope_caveats(const Database& db, DefId def);

} // namespace spice::query::old::dspf
