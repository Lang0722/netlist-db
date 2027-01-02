// What an agent is told of the tools before it uses one.
#include "agent/tools.h"

namespace spice::agent {

// (Some programs give a model only the first 2,000 letters)
std::string_view about_the_tools() {
    return "The tools circuit_… know a netlist of a circuit: all its files are read, parameters "
           "are calculated, and nets are followed through all levels. A netlist is a graph, not "
           "code, and can have millions of lines: go through it by its connections, and do not "
           "search or read its text from the beginning. Start with circuit_overview and go down "
           "with circuit_level, one level at a time. circuit_trace follows a signal through gates, "
           "registers and blocks: back to what decides it, forward to what follows it, or from "
           "one net to another. circuit_net tells what is on a net of any size, also a supply or "
           "a clock. circuit_devices finds devices by what they are, how large they are, and the "
           "nets that they are on. circuit_values tells where a value comes from. circuit_text "
           "has the lines as they are written.\n\n"
           "A path names an instance level by level, X1.X2.M3. A net has the path of the highest "
           "level it is in: XLDO.gate. The ground is the net 0 in the answers, also where the "
           "netlist writes gnd or gnd!. In a file that only defines cells the path begins with a "
           "top cell (TOPCELL.X1), and that of a cell that nothing uses with its name in "
           "parentheses. A netlist from Virtuoso puts a letter before the names of the schematic "
           "there: /I0/M7 is xi0.mm7. All tools take both. w='2*wn'=800n is a formula of the "
           "netlist and its value in this instance. What is alike is in one row: x<{i}> with "
           "a=n<{i+1}> for i=0..31 stands for 32 of them, and a name alone has the numbers in it: "
           "x<{0..31}>.y. The pins of a bus go one by one: a<{7..0}>=n<{0..7}>.\n\n"
           "What stands in parentheses at the end of an answer says what makes it less certain. "
           "The tools see the files as they are saved, and the first run of an .alter.";
}

} // namespace spice::agent
