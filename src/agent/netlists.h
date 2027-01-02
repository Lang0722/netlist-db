// The netlists that an agent names by their files. Each question reads the files again that have
// changed since the last one: who has edited a netlist asks about the new one. The listing beside
// one gives its operating point.
#pragma once

#include <cstddef>
#include <list>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "agent/bench.h"
#include "agent/tools.h"
#include "deck/file_stamp.h"

namespace spice::agent {

// How one is read
struct Reading {
    std::string file;                  // with its whole path
    std::vector<LibOverride> sections; // another corner
    TitleLine title_line = TitleLine::Auto;
    std::vector<std::string> more; // files with cells and models that it does not have
    std::string listing;           // empty: the one beside it, if there is one
    std::size_t point = 0;         // of the operating points in that, from 1; 0: the first good one
};

class Netlists {
  public:
    // Reads the one in `how.file` so, from now on. False: `fault`, and it is read as before. It can
    // be read and its listing not: then `fault` says that
    bool open(const Reading& how, std::string& fault);
    // The answer of a tool about the netlist in `file`, read as it was opened last, or as it is.
    // `folder`: where the agent works
    Answer call(const Tool& tool, const std::string& file, const std::string& folder,
                const Value& arguments);

  private:
    struct One {
        Reading how;
        std::unique_ptr<Netlist> netlist; // null: it is not in memory
        std::vector<std::pair<std::string, FileStamp>> listings;
    };

    One& one_of(const std::string& file);
    // null: `fault`
    std::unique_ptr<Netlist> read(const Reading& how, std::string& fault);
    static void read_results(One& one, std::string& fault);
    static bool has_new_results(const One& one);

    std::list<One> all_; // the one that was asked about last is the last
};

} // namespace spice::agent
