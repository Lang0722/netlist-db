// How the names of a back-annotated DSPF fit the netlist: what the
// resolver of the names (back_annotated/names.h) fills (`NameFit`), the
// diagnostics (diags.h) report, and the load holds (`BlocksBelow`,
// `PinCounts`).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "query/flat_map.h"
#include "query/ids.h"

namespace spice::query {
class PathsBelow;
}

namespace spice::query::dspf {

// The most examples that a diagnostic or a caveat shows of a list of
// names (`first_names` in diags.h)
constexpr std::size_t kExamples = 5;

// An instance below the scope that a name of the file reaches
struct PathBelow {
    std::string path; // the element names in lower case, joined by `.`
    DefId def;
    std::uint32_t blocks = 0; // the blocks of its nets
};

// The blocks of a back-annotated file that name a net below its scope,
// and the instances there that its names reach.
class BlocksBelow {
  public:
    // Sets `block` to the block of the net with the key `key` of the
    // instance `path` below the scope.
    bool block(std::string_view path, std::uint32_t key, std::uint32_t& block) const;
    // The number of blocks
    std::size_t size() const { return blocks_.size(); }
    // The instances below the scope, in the order they were found
    const std::vector<PathBelow>& instances() const { return instances_; }

    // The block `block` names the net with the key `key` of the instance
    // `id` of the `PathsBelow` of the file. A second block of one net is
    // not kept.
    void add(std::uint32_t id, std::uint32_t key, std::uint32_t block);
    // Takes the instances of `tree`, whose ids are those given to `add`.
    void finish(const PathsBelow& tree);

  private:
    std::vector<PathBelow> instances_; // the instance of id `k + 1` is at `k`
    std::unordered_map<std::string, std::uint32_t> ids_; // by path
    FlatMap blocks_;                                     // by (id, net key)
    std::vector<std::uint32_t> counts_;                  // the blocks of each id
};

// Why a name of the file fits no part of the netlist, in the order of
// the diagnostics
enum class Reason : std::uint8_t {
    InstanceMissing, // a name on the path is no instance below the scope
    NetMissing,      // the instance has no net of the name (`*|NET`)
    DeviceMissing,   // the instance has no element of the name (`*|I`)
    PinUnknown,      // the pin name names no terminal of the element (`*|I`)
};
constexpr std::size_t kReasons = 4;

// What a name of the file that does not resolve is
enum class NameOf : std::uint8_t {
    Block,  // the name of a `*|NET` block
    Record, // the instance path of a `*|I` record
};

// The names of one reason: how many, and the first few as examples
struct Misses {
    std::size_t blocks = 0;  // `*|NET` blocks
    std::size_t records = 0; // `*|I` records
    std::vector<std::string> examples;

    // Counts a name; `example()` gives its text when it is one of the
    // first.
    template <class Example>
    void add(NameOf of, Example example) {
        ++(of == NameOf::Record ? records : blocks);
        if (examples.size() < kExamples) examples.push_back(example());
    }
};

// How the `*|I` records of a file fit the netlist
struct PinCounts {
    std::size_t records = 0;
    std::size_t resolved = 0;
};

// How the names of a back-annotated file fit the netlist
struct NameFit {
    BlocksBelow below;
    // The names of the blocks with no divider that name no net of the
    // scope (diagnostic `dspf_net_unmatched`)
    std::vector<std::string> unmatched;
    std::array<Misses, kReasons> misses; // by `Reason`
    PinCounts pins;
    // The blocks (their indices in the file) that hold a `*|I` record
    // whose path names an element that is not there, in file order, each
    // once: HSPICE does not expand them.
    std::vector<std::uint32_t> not_expanded;
    // A `*|NET` or `*|I` name holds the divider.
    bool hierarchical = false;

    Misses& of(Reason reason) { return misses[static_cast<std::size_t>(reason)]; }
    // The number of blocks that give no parasitics
    std::size_t unmatched_blocks() const;
};

} // namespace spice::query::dspf
