#include "query/dspf/included/attach.h"

#include <algorithm>
#include <memory>
#include <unordered_map>
#include <utility>

#include "query/defs.h"
#include "query/dspf/diags.h"
#include "query/netkey.h"

namespace spice::query::dspf {

namespace {

using std::string;

// The definitions that the lines of one file were lowered into, by the
// line of their `.SUBCKT` (made once for the file)
class DefsByLine {
  public:
    // The definitions of the lines of the file `file`. `top`: those of
    // its top-level lines. `fallback`: the definition of a block whose
    // lines are of none (that of the first `.SUBCKT` of the file, or the
    // top level).
    DefsByLine(const Database& db, std::uint32_t file, std::vector<DefId> top, DefId fallback)
        : top_(std::move(top)), fallback_{fallback} {
        for (std::uint32_t i = 0; i < db.defs.size(); ++i) {
            const LocIdx loc = db.defs[i].loc;
            if (loc.file == file) subckt_[loc.line].push_back(DefId{i});
        }
        std::sort(top_.begin(), top_.end());
        top_.erase(std::unique(top_.begin(), top_.end()), top_.end());
    }

    // The definitions that hold a block whose first parasitic line is in
    // `at`: those that its lines were lowered into, else (no parasitic
    // line, or lines of no definition) the fallback. The block is
    // attached to them, and its parasitics are counted there.
    const std::vector<DefId>& holders(DefLine at) const {
        if (at == kNoDefLine) return fallback_;
        if (at == kTopLevelLines) return top_.empty() ? fallback_ : top_;
        const auto found = subckt_.find(at);
        return found == subckt_.end() ? fallback_ : found->second;
    }

  private:
    std::vector<DefId> top_; // sorted, each once
    // By the line of a `.SUBCKT` of the file: its definitions (one for
    // each place that includes the file), in order
    std::unordered_map<std::uint32_t, std::vector<DefId>> subckt_;
    std::vector<DefId> fallback_;
};

// Sets the keys of the net and of the nodes of `block` that the deck has.
// The name of the block is interned: an internal net is often named only
// on its `*|NET` line.
void set_keys(Database& db, IncludedBlock& block) {
    DspfNet& net = block.net;
    net.key = net_key(db, db.names.intern(net.name));
    for (const string& name : block.node_names) {
        const std::uint32_t key = asked_key(db, name);
        // ground is a node of the block named for it only
        if (key != kNoKey && (key != kGroundKey || net.key == kGroundKey)) net.nodes.push_back(key);
    }
    net.nodes.push_back(net.key);
    std::sort(net.nodes.begin(), net.nodes.end());
    net.nodes.erase(std::unique(net.nodes.begin(), net.nodes.end()), net.nodes.end());
}

// The blocks of one definition, from one file
struct DefGroup {
    DefId def;
    // The definitions of the parasitic lines of its blocks, each once
    // (few: the lines of the definition, and the top-level lines of the
    // file when it is included there). The names of those lines give the
    // levels that the file flattens.
    std::vector<DefLine> def_lines;
    std::size_t blocks = 0;
    std::vector<DspfNet> nets;
};

// The groups of the blocks of one file, in the order of their first block
class Groups {
  public:
    // The group of `def`, a new one when it has none
    DefGroup& of(DefId def) {
        const auto added = by_def_.emplace(def.index, groups.size());
        if (added.second) groups.push_back(DefGroup{def, {}, 0, {}});
        return groups[added.first->second];
    }

    std::vector<DefGroup> groups;

  private:
    std::unordered_map<std::uint32_t, std::size_t> by_def_;
};

// Attaches the blocks `group` of the file `file`, read from `source`: its
// definition gets them, and is flattened by the file, whose parasitic
// lines name the levels `prefixes`.
void attach_group(Database& db, std::uint32_t file, const std::shared_ptr<const Source>& source,
                  DefGroup group, NameSet prefixes) {
    const string& path = db.files[file].path;
    if (flattened(db, group.def) == nullptr) {
        db.flattened.emplace_back(group.def, path, source->facts.chars.divider,
                                  std::move(prefixes));
    }
    db.included_dspf.emplace_back(DspfBlocks(path, source, std::move(group.nets)), group.def,
                                  file);
}

// Attaches the blocks of one included file (see `attach_included`).
void attach_file(Database& db, IncludedFile included, const std::vector<DefId>& top,
                 std::vector<Diag>& diags) {
    IncludedRead& read = included.read;
    const std::uint32_t file = included.file;
    stray_diag(read.stray.count, LocIdx{file, read.stray.first_line}, diags);
    std::vector<const DspfNet*> big;
    for (const IncludedBlock& block : read.blocks) {
        if (block.net.unchecked) big.push_back(&block.net);
    }
    if (!big.empty()) too_large_diag(big, LocIdx{file, big.front()->at.line}, diags);

    const DefLookup first = find_def(db, read.source.facts.subckt);
    const DefId fallback = first.kind == DefLookup::Kind::Found ? first.def : kRoot;
    const DefsByLine defs(db, file, top, fallback);

    // the keys of each block, the counts of its definitions, and the size
    // of each group
    Groups by_def;
    for (IncludedBlock& block : read.blocks) {
        set_keys(db, block);
        for (const DefId def : defs.holders(block.def)) {
            RcCounts& counts = db.parasitic_counts[def.index];
            counts.resistors += block.net.r.count;
            counts.capacitors += block.net.c.count;
            DefGroup& group = by_def.of(def);
            ++group.blocks;
            const std::vector<DefLine>& lines = group.def_lines;
            if (block.def != kNoDefLine &&
                std::find(lines.begin(), lines.end(), block.def) == lines.end()) {
                group.def_lines.push_back(block.def);
            }
        }
    }
    for (DefGroup& group : by_def.groups) group.nets.reserve(group.blocks);
    for (IncludedBlock& block : read.blocks) {
        const std::vector<DefId>& holders = defs.holders(block.def);
        for (std::size_t k = 0; k + 1 < holders.size(); ++k) {
            by_def.of(holders[k]).nets.push_back(block.net);
        }
        by_def.of(holders.back()).nets.push_back(std::move(block.net));
    }
    read.blocks = {};

    const auto source = std::make_shared<const Source>(std::move(read.source));
    for (DefGroup& group : by_def.groups) {
        NameSet prefixes;
        for (const DefLine line : group.def_lines) {
            const auto named = read.prefixes.find(line);
            if (named == read.prefixes.end()) continue;
            for (std::size_t k = 0; k < named->second.size(); ++k) {
                prefixes.add(named->second.name(k));
            }
        }
        attach_group(db, file, source, std::move(group), std::move(prefixes));
    }
}

} // namespace

void attach_included(Database& db, std::vector<IncludedFile> files,
                     const std::vector<std::vector<DefId>>& file_defs, std::vector<Diag>& diags) {
    if (files.empty()) return;
    db.parasitic_counts.assign(db.defs.size(), RcCounts{});
    for (IncludedFile& file : files) {
        const std::vector<DefId>& top = file_defs[file.file];
        attach_file(db, std::move(file), top, diags);
    }
}

} // namespace spice::query::dspf
