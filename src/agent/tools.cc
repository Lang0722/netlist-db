#include "agent/tools.h"

#include <algorithm>

#include "agent/answers.h"
#include "text/chars.h"

namespace spice::agent {

using std::string;
using std::string_view;
using Kind = Argument::Kind;
using File = Argument::File;

namespace {

constexpr const char* kLevel =
    "Path of an instance (X1.X2) or name of a cell; \"\" is the top level. Without it: the level "
    "that is open in the workbench, or else the top level";

// What each of them takes, too
constexpr Argument kNetlist = {"netlist", Kind::Text,
                               "The file of another netlist than the open one, such as a testbench",
                               false, File::Read};

std::vector<Tool> with_netlist(std::vector<Tool> tools) {
    for (Tool& tool : tools) tool.arguments.push_back(kNetlist);
    return tools;
}

} // namespace

const std::vector<Tool>& tools() {
    static const std::vector<Tool> all = with_netlist({
        {"circuit_overview",
         "What the netlist is: its files, the top level, the cells with their sizes, what is "
         "simulated (analyses, measurements, corner, temperature, options, parameters), the "
         "operating point that is shown, the files with results of simulations, and how many "
         "checks there are. Begin with it when you do not know the netlist yet.",
         {{"first", Kind::Number,
           "Of a netlist with very many cells: only these, from this one on, by size"}},
         overview},
        {"circuit_level",
         "One level of the circuit: the ports with the nets that they are connected to above, its "
         "parameters, every element with its nets and calculated values, mirrors and differential "
         "pairs, the operating point if there is one, and the checks of this cell. In a large "
         "level the elements that are alike are in one row, x<{i}> for i=0..31, and the pins of a "
         "block by what they do: in, out, supply. Go down with the names of the instances.",
         {{"path", Kind::Text, kLevel},
          {"only", Kind::Texts,
           "Names of elements and nets of this level: only these, with the nets that are only "
           "between them and those that lead to the rest"},
          {"first", Kind::Number, "The first element, or row, to list, from 1"}},
         level},
        {"circuit_net",
         "Everything that is on a net, through all levels of the hierarchy: drains, sources, "
         "gates, resistors, capacitors and bulks with their devices, and the voltage in the "
         "operating point. Of a net with very many pins, as a supply or a clock: how many of "
         "which devices, gates and registers, and which blocks have how many of them.",
         {{"net", Kind::Text,
           "Its full name (XLDO.gate), or its name in the open level or in that of path", true},
          {"path", Kind::Text, "The level in which the net has this name"},
          {"first", Kind::Number, "Of a net with very many pins: the first block to list, from 1"}},
         net},
        {"circuit_trace",
         "Follows a signal through gates, registers, transistors and blocks in all levels, in one "
         "call: back to what decides a net, forward to what follows it, or the shortest way "
         "between two nets. What drives and what is read comes from the transistors, and not from "
         "names. Each line has a step, a net, what sets it, and the nets that this one follows. A "
         "cell of up to 200 transistors is one step; with path you see the transistors in it. It "
         "stops at registers, sources, supplies and inputs, and says where.",
         {{"net", Kind::Text,
           "Its full name (XLDO.gate), or its name in the open level or in that of path", true},
          {"path", Kind::Text, "The level in which the net has this name"},
          {"direction", Kind::Text, "back (without it) or forward"},
          {"to", Kind::Text, "Another net: only the way between the two, whichever way it goes"},
          {"depth", Kind::Number,
           "How many steps far; without it 20, and to a net as far as needed"},
          {"through_registers", Kind::Yes, "true: go on behind registers"},
          {"first", Kind::Number, "The first row to list, from 1"}},
         trace},
        {"circuit_find",
         "Where something is: instances, devices, nets and cells by a part of the name or of the "
         "path. The whole name of a cell gives all places where it is used, also of one that the "
         "netlist does not have. * and ? stand for any letters; paths may look as other tools "
         "write them: X1.X2.M3, /I1/I2/M3, v(x1.out).",
         {{"text", Kind::Text, "The name, or a part of it", true},
          {"first", Kind::Number, "The first one to list, from 1"}},
         find},
        {"circuit_devices",
         "The devices in a level and in all levels below it that fit a filter, with their sizes, "
         "parameters and operating points, and of many of them how many have which model and size. "
         "All parts of the filter must hold: a word is a part of a name, a model, a type or a "
         "cell, and there are conditions, for example: nch l<40n m>=2 net=vout. A net that the "
         "level has is followed through all levels: net=clk for any pin on it, g=clk for the "
         "gates, d=vdd.",
         {{"path", Kind::Text,
           "Path of an instance or name of a cell: only what is in it. Without it: the whole "
           "netlist"},
          {"where", Kind::Text,
           "Conditions: w, l, nf, m, width (W times m), w/l, wl, value, any other parameter, name, "
           "model, cell, type, net, a pin (d, g, s, b), path; with an operating point also id, "
           "vgs, vds, vth, vov, margin (Vds minus Vdsat), gm, gm/id, region=linear. With =, !=, <, "
           ">, <=, >=, and * and ? in names. Without it: all"},
          {"first", Kind::Number, "The first one to list, from 1"}},
         devices},
        {"circuit_values",
         "What a value is and where it comes from: each definition that took part in it, with its "
         "file and line: the line of the device or the instance, the default of its cell, .param "
         "lines, formulas. Of a device also its model card, for a MOSFET the bin that HSPICE "
         "chooses by its L and W, and the values that are written on the card.",
         {{"path", Kind::Text,
           "Path of a device or an instance, or name of a cell; \"\" is the top level. Without "
           "it: the level that is open"},
          {"names", Kind::Texts,
           "Only these, also with * and ?: of a device its values (w, l, m) or those of its model "
           "card (vth0), of a level its parameters, and those that it reads from above. Without "
           "it: all, but of the card only which one it is"}},
         values},
        {"circuit_checks",
         "What looks like a mistake: missing cells and models, wrong numbers of pins, open gates "
         "and inputs, nets that nothing drives, bulks on the wrong supply, mirrors and pairs that "
         "do not match, and with an operating point those that are not in saturation. It is a "
         "first look at the netlist, no LVS or ERC, and some of it can be intended.",
         {{"path", Kind::Text, "Only those in this cell or instance, and in all levels below it"},
          {"kind", Kind::Text,
           "Only those of one kind, as the answer names them: open gate; or error, warning or "
           "note"},
          {"first", Kind::Number, "The first one to list, from 1"}},
         checks},
        {"circuit_compare",
         "What is different in the circuit from another version of the netlist, cell by cell: "
         "sizes, models, connections, new and missing devices, parameters, models and commands, "
         "and "
         "which checks are new or gone. Another order of the lines, other names of nets, and "
         "numbers that are written in another way are no difference.",
         {{"file", Kind::Text, "The file of the older version", true, File::Read},
          {"cell", Kind::Text,
           "Only what is different in this cell: its name, or an instance of it; top is the top "
           "level"},
          {"first", Kind::Number, "Of this cell: the first difference to list, from 1"}},
         compare},
        {"circuit_text",
         "The lines of a cell in the netlist as they are written, from .subckt to .ends, with "
         "their numbers, or the lines around a device: to see comments, formulas and values of "
         "the layout, and before you change something.",
         {{"path", Kind::Text,
           "Path of an instance or a device, or name of a cell; \"\" is the file from its "
           "beginning. Without it: the cell that is open"},
          {"first", Kind::Number, "The first line of the cell to show, from 1"}},
         text_of_cell},
        {"circuit_save_cell",
         "Writes a cell to a file of its own, with all that it needs: the cells that it uses, the "
         "parameters, options and global nets of the netlist, and the model files by their full "
         "paths. A testbench includes this file and simulates the block alone, also one of a "
         "netlist with a million lines, or with a top level and analyses of its own. The answer "
         "has the line of its instance, with the parameters that it has in the circuit, and what "
         "its ports are on there. The netlist stays as it is.",
         {{"cells", Kind::Texts,
           "Path of an instance (with its parameters), or name of a cell. Several, if one "
           "testbench needs them all: two such files would both have the models. Without it: the "
           "cell that is open in the workbench"},
          {"file", Kind::Text,
           "The file to write, such as verify/ota/ota.sp. One that is there is only replaced if "
           "this tool has written it and nobody has changed it since",
           true, File::Written}},
         save_cell},
    });
    return all;
}

bool Tool::writes() const {
    return std::any_of(arguments.begin(), arguments.end(),
                       [](const Argument& one) { return one.file == File::Written; });
}

const Tool* tool_named(string_view name) {
    for (const Tool& tool : tools()) {
        if (tool.name == name) return &tool;
    }
    return nullptr;
}

string netlist_of(const Value& arguments, const string& folder) {
    const string* file = arguments[kNetlist.name].string();
    return file == nullptr || trim(*file).empty() ? "" : whole_path(folder, trim(*file));
}

void write_schema(query::JsonWriter& out, const std::vector<Argument>& arguments) {
    out.begin_object();
    out.string("type", "object");
    out.key("properties");
    out.begin_object();
    for (const Argument& one : arguments) {
        out.key(one.name);
        out.begin_object();
        switch (one.kind) {
        case Kind::Text: out.string("type", "string"); break;
        case Kind::Yes: out.string("type", "boolean"); break;
        case Kind::Number:
            out.string("type", "integer");
            out.number("minimum", 1);
            break;
        case Kind::Texts:
            out.string("type", "array");
            out.key("items");
            out.begin_object();
            out.string("type", "string");
            out.end_object();
            out.number("minItems", 1);
            break;
        }
        out.string("description", one.about);
        out.end_object();
    }
    out.end_object();
    out.key("required");
    out.begin_array();
    for (const Argument& one : arguments) {
        if (one.is_needed) out.string(one.name);
    }
    out.end_array();
    out.boolean("additionalProperties", false);
    out.end_object();
}

Answer call(const Tool& tool, Bench& bench, const Value& arguments) {
    Given given;
    Answer answer;
    answer.is_error =
        !given.read(tool.arguments, arguments, answer.text) || !tool.run(bench, given, answer.text);
    answer.text = cut(std::move(answer.text));
    return answer;
}

} // namespace spice::agent
