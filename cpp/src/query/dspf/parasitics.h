// What the answers say of the DSPF files that the load holds: the
// parasitics of a net (`net_info`), the files (`summary`), and the
// caveats of a definition (`subckt_info`).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/answers.h"
#include "query/model.h"

namespace spice::query::dspf {

// The parasitics of the block `block` of `blocks`, with the caveats of
// its numbers
Parasitics block_parasitics(const DspfBlocks& blocks, std::uint32_t block);

// The parasitics of the block `block` of the back-annotated file `dspf`,
// with the caveat of the rail nets; for a block that HSPICE does not
// expand, what it writes instead.
Parasitics block_parasitics(const BackAnnotatedDspf& dspf, std::uint32_t block);

// Sets `parasitics` to those of the net with the key `key` in the scope
// `path` with the definition `def`. False when no DSPF has a block of it
// for that scope.
bool net_parasitics(const Database& db, std::string_view path, DefId def, std::uint32_t key,
                    Parasitics& parasitics);

// Sets `parasitics` to the parasitics of the included DSPF of the
// definition `def`. False when it has none.
bool def_parasitics(const Database& db, DefId def, DefParasitics& parasitics);

// The DSPF files, for `Summary::dspf`: the included ones, then those of
// `.option sim_dspf`
std::vector<DspfFile> dspf_files(const Database& db);

// The caveats of the definition `def` for `subckt_info`: each
// back-annotated file whose names reach instances of `def` below its
// scope
std::vector<std::string> below_scope_caveats(const Database& db, DefId def);

} // namespace spice::query::dspf
