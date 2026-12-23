#include "text/command_names.h"

#include <algorithm>
#include <cstddef>
#include <iterator>

#include "text/chars.h"

namespace spice {

namespace {

// Sorted, for the binary search of `is_known_command`.
constexpr std::string_view kKnownCommands[] = {
    "ac", "acphasenoise", "alias", "alter", "appendmodel", "biaschk", "check",
    "dc", "dcmatch", "dcvolt", "del", "dellib", "design_exploration", "disto",
    "dout", "ebd", "element_variation", "end_element_variation",
    "end_global_variation", "end_local_variation", "end_variation", "envelope",
    "fft", "four", "fsoptions", "global", "global_variation", "graph",
    "hb", "hbac", "hblin", "hblsp", "hbnoise", "hbosc", "hbxf", "hdl", "ibis",
    "icm", "if", "layerstack", "lin", "load", "local_variation", "lprint",
    "lstb", "malias", "material", "mea", "meas", "measure", "mosra",
    "mosraprint", "noise", "op", "pat", "pkg", "plot", "power", "powerdc",
    "print", "probe", "prot", "protect", "pz", "sample", "save", "sens",
    "shape", "sn", "snac", "snft", "snnoise", "snosc", "snxf", "stateye",
    "stim", "surge", "sweepblock", "temp", "temperature", "tf", "title",
    "tran", "trannoise", "unpr", "unprot", "unprotect", "variation", "vec",
    "verilog", "width",
};

// A command whose short forms HSPICE reads: the word, the length of the
// shortest start of it that names it, and the longest form (a longer word
// is another word). Measured on HSPICE: `.subc` is `.subckt`, `.subckts`
// is an unknown command.
struct ShortForm {
    std::string_view word;
    std::size_t shortest;
    std::string_view longest;
};

// The first match wins: `else` is before `elseif`.
constexpr ShortForm kShortForms[] = {
    {"alter", 3, "alter"},
    {"connect", 2, "connect"},
    {"data", 2, "data"},
    {"else", 3, "else"},
    {"elseif", 5, "elseif"},
    {"enddata", 4, "enddata"},
    {"endif", 4, "endif"},
    {"graph", 2, "graph"},
    {"include", 2, "include"},
    {"lib", 2, "lib"},
    {"macro", 2, "macro"},
    {"measure", 2, "measure"},
    {"model", 2, "model"},
    {"option", 3, "options"},
    {"param", 2, "parameters"},
    {"plot", 2, "plot"},
    {"print", 3, "print"},
    {"probe", 3, "probe"},
    {"protect", 4, "protect"},
    {"subckt", 2, "subckt"},
    {"temp", 2, "temperatures"},
    {"unprot", 2, "unprotects"},
};

} // namespace

std::string_view canonical_command(std::string_view cmd) {
    for (const ShortForm& form : kShortForms) {
        bool is_start = form.longest.substr(0, cmd.size()) == cmd;
        if (cmd.size() >= form.shortest && is_start) return form.word;
    }
    return cmd;
}

std::string command_of(std::string_view written) {
    std::string lower = ascii_lower(written);
    return std::string(canonical_command(lower));
}

bool is_known_command(std::string_view cmd) {
    return std::binary_search(std::begin(kKnownCommands), std::end(kKnownCommands), cmd);
}

} // namespace spice
