// The netlists that an agent names by their files. Each is read once, and again when one of its
// files has changed since: who has edited a netlist asks about the new one. The listing beside one
// gives its operating point.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <list>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "agent/bench.h"
#include "agent/tools.h"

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
    // What tells a file apart from a later version of it
    struct Stamp {
        explicit Stamp(const std::string& file);
        bool operator!=(const Stamp& other) const {
            return is_there != other.is_there || size != other.size || time != other.time;
        }
        bool is_there = false;
        std::uint64_t size = 0;
        std::filesystem::file_time_type time{};
    };
    using Stamps = std::vector<std::pair<std::string, Stamp>>;
    struct One {
        Reading how;
        std::unique_ptr<Netlist> netlist; // null: it is not in memory
        Stamps files;            // that it was read from, and where one that is missing could come
        bool is_certain = false; // none of them was written just when it was read
        Stamps listings;
    };

    One& one_of(const std::string& file);
    static Stamps stamps_of(const std::vector<std::string>& files);
    static bool is_changed(const Stamps& all);
    bool read(One& one, std::string& fault);
    static void read_results(One& one, std::string& fault);

    std::list<One> all_; // the one that was asked about last is the last
};

} // namespace spice::agent
