// `circuit_compare`: what is different from another version of the netlist, and what that did to
// the checks.
#include <string>

#include "agent/answers.h"
#include "agent/difference.h"

namespace spice::agent {

using std::string;

bool compare(Bench& bench, const Given& given, string& text) {
    const string file = bench.whole_path(*given.text("file"));
    const std::unique_ptr<Netlist> was = bench.netlist().other(file, text);
    if (was == nullptr) return false;
    Part part;
    if (const string* cell = given.text("cell")) part.cell = *cell;
    part.first = given.number("first", 1);
    return difference_text(bench, {*was, "the older " + bench.file_name(file), {}}, part, text);
}

} // namespace spice::agent
