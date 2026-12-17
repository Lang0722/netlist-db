#include "query/old/dspf/fit.h"

#include "query/old/paths/below.h"

namespace spice::query::old::dspf {

bool BlocksBelow::block(std::string_view path, std::uint32_t key, std::uint32_t& block) const {
    const auto id = ids_.find(std::string(path));
    return id != ids_.end() && blocks_.find(pair_key(id->second, key), block);
}

void BlocksBelow::add(std::uint32_t id, std::uint32_t key, std::uint32_t block) {
    if (!blocks_.insert(pair_key(id, key), block)) return;
    if (id >= counts_.size()) counts_.resize(id + 1);
    ++counts_[id];
}

void BlocksBelow::finish(const PathsBelow& tree) {
    // the scope (id 0) has no path below it
    for (std::uint32_t id = 1; id < tree.size(); ++id) {
        const Below& level = tree.level(id);
        const std::uint32_t blocks = id < counts_.size() ? counts_[id] : 0;
        instances_.push_back(PathBelow{level.path, level.scope.def, blocks});
        ids_[level.path] = id;
    }
}

std::size_t NameFit::unmatched_blocks() const {
    std::size_t count = unmatched.size();
    for (const Misses& m : misses) count += m.blocks;
    return count;
}

} // namespace spice::query::old::dspf
