// The diagnostics of the DSPF files: of a back-annotated one, the names
// that do not fit the netlist (`fit_diags`: one for each file and reason,
// with the counts and the first few names, each with why it does not
// resolve); of an included one, the R and C lines of its blocks that are
// devices; of both, the blocks too large to hold.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/dspf/fit.h"
#include "query/dspf/format/source.h"
#include "query/model.h"

namespace spice::query::dspf {

// The first `kExamples` of `count` names with `, ` between them, then
// `, …` when there are more. `name(k)` gives the name `k` as answers show
// it.
template <class Name>
std::string first_names(std::size_t count, Name name) {
    std::string shown;
    for (std::size_t k = 0; k < count && k < kExamples; ++k) {
        if (k > 0) shown += ", ";
        shown += name(k);
    }
    if (count > kExamples) shown += ", …";
    return shown;
}

// The clause of a caveat or a diagnostic on the `count` records of
// `blocks` blocks that came past the block limit
// (`DspfNet::records_past_limit`)
std::string past_limit_records(std::uint32_t count, std::size_t blocks);

// The file and the `.option sim_dspf` line that the diagnostics are for
struct FitPlace {
    std::string_view file;
    LocIdx loc;
    std::string_view scope; // the definition of the scope, as answers show it
};

// Adds the diagnostics of `fit` (after `dspf_net_unmatched`) to `diags`,
// in the order of `Reason`.
void fit_diags(const NameFit& fit, const FitPlace& place, std::vector<Diag>& diags);

// Adds the warning of the blocks `big`, which were too large to hold
// (`DspfNet::unchecked`), when there are some; it is on the line `loc`.
void too_large_diag(const std::vector<const DspfNet*>& big, LocIdx loc, std::vector<Diag>& diags);

// Adds the warning of the `count` R and C lines in the blocks of an
// included DSPF that are devices, when there are some; `first` is the
// first one.
void stray_diag(std::size_t count, LocIdx first, std::vector<Diag>& diags);

// Adds the warning of the blocks `unmatched` (their names) among the
// `blocks` blocks of the file of `place`, when there are some.
void unmatched_diag(const std::vector<std::string>& unmatched, std::size_t blocks,
                    const FitPlace& place, std::vector<Diag>& diags);

// The warning of a `.option sim_dspf` file that cannot be opened (looked
// for at `path`)
Diag file_missing(std::string_view file, std::string_view path, LocIdx loc);

// The warning of a `.option sim_dspf` file that failed to be read to its
// end
Diag read_failed(std::string_view file, const ReadError& error, LocIdx loc);

// The warning of a `.option sim_dspf` whose scope names nothing
Diag scope_unknown(std::string_view scope, std::string_view file, LocIdx loc);

} // namespace spice::query::dspf
