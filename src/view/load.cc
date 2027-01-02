// A netlist together with the files that hold what it lacks.
#include "view/load.h"

#include "dspf/read.h"
#include "netlist/complete.h"
#include "spice/netlist.h"
#include "spice/parser.h"

namespace spice::view {

std::unique_ptr<query::Session> load(query::LoadOptions options,
                                     const std::vector<std::string>& more,
                                     query::LoadError& error) {
    options.as_written = true;
    if (more.empty()) return query::Session::load(options, error);
    if (query::Session::parse(options, {}, error) == nullptr) {
        return nullptr; // (it says why the netlist cannot be read)
    }
    const auto parsed = std::make_shared<query::Parsed>();
    dspf::IncludedReads reads;
    ParseOptions how;
    how.supply = [&](const std::string& path, SuppliedText& text) {
        return reads.supply(path, text);
    };
    how.stand_ins = options.stand_ins;
    how.lib_overrides = options.lib_overrides;
    how.title_line = options.title_line;
    std::vector<std::string> files = {options.path};
    files.insert(files.end(), more.begin(), more.end());
    parsed->deck = parse_deck(files, how);
    parsed->netlist = build_netlist(parsed->deck, 0);
    std::vector<Netlist> others;
    for (std::size_t k = 1; k < parsed->deck.top_files.size(); ++k) {
        others.push_back(build_netlist(parsed->deck, k));
    }
    complete(parsed->netlist, std::move(others));
    parsed->dspf_reads = reads.take();
    return query::Session::of_parse(parsed, options, error);
}

} // namespace spice::view
