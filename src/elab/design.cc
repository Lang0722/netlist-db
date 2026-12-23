#include "spice/design.h"

namespace spice {

Design::Design(const std::vector<std::string>& paths, const ParseOptions& parse_options,
               const ElabOptions& elab_options)
    : deck(parse_deck(paths, parse_options)), netlist(build_netlist(deck)),
      has_circuit(elaborate(netlist, elab_options, circuit)) {}

} // namespace spice
