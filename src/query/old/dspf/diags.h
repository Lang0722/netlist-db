// The diagnostics of the DSPF files: the names of a back-annotated one that
// do not fit the netlist (one per file and reason), the R and C lines of an
// included one that are devices, and the blocks too large to hold.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/old/dspf/fit.h"
#include "dspf/format/source.h"
#include "query/old/model.h"

namespace spice::query::old::dspf {

// The first `kExamples` of `count` names, then `, …` when there are more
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

// The clause on records past the block limit (`DspfNet::records_past_limit`)
std::string past_limit_records(std::uint32_t count, std::size_t blocks);

struct FitPlace {
    std::string_view file;
    LocIdx loc;
    std::string_view scope; // the scope's definition, as answers show it
};

// After `dspf_net_unmatched`, in the order of `Reason`
void fit_diags(const NameFit& fit, const FitPlace& place, std::vector<Diag>& diags);

// The blocks too large to hold (`DspfNet::unchecked`), if any
void too_large_diag(const std::vector<const DspfNet*>& big, LocIdx loc, std::vector<Diag>& diags);

// The R and C lines in the blocks of an included DSPF that are devices
void stray_diag(std::size_t count, LocIdx first, std::vector<Diag>& diags);

void unmatched_diag(const std::vector<std::string>& unmatched, std::size_t blocks,
                    const FitPlace& place, std::vector<Diag>& diags);

// A `.option sim_dspf` file that cannot be opened at `path`
Diag file_missing(std::string_view file, std::string_view path, LocIdx loc);

Diag read_failed(std::string_view file, const ReadError& error, LocIdx loc);

Diag scope_unknown(std::string_view scope, std::string_view file, LocIdx loc);

} // namespace spice::query::old::dspf
