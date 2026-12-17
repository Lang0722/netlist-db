// How the names of a back-annotated DSPF fit the netlist: filled by
// back_annotated/names.h, reported by diags.h, kept by the load.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "text/flat_map.h"
#include "query/old/ids.h"

namespace spice::query::old {
class PathsBelow;
}

namespace spice::query::old::dspf {

// The most names that a diagnostic or a caveat shows of a list
constexpr std::size_t kExamples = 5;

// An instance below the scope that a name of the file reaches
struct PathBelow {
    std::string path; // the element names in lower case, joined by `.`
    DefId def;
    std::uint32_t blocks = 0; // of its nets
};

// The blocks of a back-annotated file that name a net below its scope,
// and the instances there that its names reach.
class BlocksBelow {
  public:
    bool block(std::string_view path, std::uint32_t key, std::uint32_t& block) const;
    std::size_t size() const { return blocks_.size(); }
    // In the order they were found
    const std::vector<PathBelow>& instances() const { return instances_; }

    // `id`: of the file's `PathsBelow`. A second block of one net is not
    // kept.
    void add(std::uint32_t id, std::uint32_t key, std::uint32_t block);
    void finish(const PathsBelow& tree);

  private:
    std::vector<PathBelow> instances_; // the instance of id `k + 1` is at `k`
    std::unordered_map<std::string, std::uint32_t> ids_; // by path
    FlatMap blocks_;                                     // by (id, net key)
    std::vector<std::uint32_t> counts_;                  // blocks by id
};

// In the order of the diagnostics
enum class Reason : std::uint8_t {
    InstanceMissing, // a name on the path is no instance below the scope
    NetMissing,      // the instance has no net of the name (`*|NET`)
    DeviceMissing,   // the instance has no element of the name (`*|I`)
    PinUnknown,      // the pin name names no terminal of the element (`*|I`)
};
constexpr std::size_t kReasons = 4;

enum class NameOf : std::uint8_t {
    Block,  // the name of a `*|NET` block
    Record, // the instance path of a `*|I` record
};

struct Misses {
    std::size_t blocks = 0;  // `*|NET` blocks
    std::size_t records = 0; // `*|I` records
    std::vector<std::string> examples;

    // `example()` is called only for the first few
    template <class Example>
    void add(NameOf of, Example example) {
        ++(of == NameOf::Record ? records : blocks);
        if (examples.size() < kExamples) examples.push_back(example());
    }
};

struct PinCounts {
    std::size_t records = 0;
    std::size_t resolved = 0;
};

struct NameFit {
    BlocksBelow below;
    // Block names with no divider that name no net of the scope
    std::vector<std::string> unmatched;
    std::array<Misses, kReasons> misses; // by `Reason`
    PinCounts pins;
    // Blocks with a `*|I` record whose path names a missing element, in
    // file order: HSPICE does not expand them (golden
    // `hier_missing_instance`).
    std::vector<std::uint32_t> not_expanded;
    bool hierarchical = false;

    Misses& of(Reason reason) { return misses[static_cast<std::size_t>(reason)]; }
    std::size_t unmatched_blocks() const;
};

} // namespace spice::query::old::dspf
