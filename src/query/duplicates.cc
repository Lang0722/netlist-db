// The element lines of a level that share a name.
#include "query/duplicates.h"

#include <algorithm>
#include <cstdint>
#include <string_view>
#include <utility>

#include "text/chars.h"

namespace spice::query {

namespace {

// One branch of an `.if` block: the branch `index` of `block`
using Branch = std::pair<const IfBlock*, std::size_t>;

struct Lines {
    bool track = false; // the level has an `.if` block
    std::vector<const ElementLine*> lines;
    // By line, in `chains`; empty when the level has no `.if` block
    std::vector<std::uint32_t> chain_of;
    // The branches that a line is in, outermost first
    std::vector<std::vector<Branch>> chains{{}};

    std::uint32_t chain(std::size_t k) const { return chain_of.empty() ? 0 : chain_of[k]; }
};

void collect(const Level& level, std::vector<Branch>& branches, Lines& out) {
    auto chain = static_cast<std::uint32_t>(out.chains.size() - 1);
    auto add = [&](const ElementLine& line) {
        if (out.track) out.chain_of.push_back(chain);
        out.lines.push_back(&line);
    };
    auto enter = [&]() {
        if (out.chains.back() == branches) return;
        chain = static_cast<std::uint32_t>(out.chains.size());
        out.chains.push_back(branches);
    };
    enter();
    std::size_t from = 0;
    for (const IfBlock& block : level.blocks) {
        for (; from < block.at.elements; ++from) add(level.elements[from]);
        for (std::size_t k = 0; k < block.branches.size(); ++k) {
            branches.push_back({&block, k});
            collect(block.branches[k].level, branches, out);
            branches.pop_back();
        }
        enter();
    }
    for (; from < level.elements.size(); ++from) add(level.elements[from]);
}

// Whether two chains have two branches of one block
bool exclusive(const std::vector<Branch>& a, const std::vector<Branch>& b) {
    for (const Branch& x : a) {
        for (const Branch& y : b) {
            if (x.first == y.first && x.second != y.second) return true;
        }
    }
    return false;
}

// How many lines of `level` and its branches have the name `name`, counted
// up to 2
std::size_t lines_named(const Level& level, std::string_view name, std::size_t count) {
    for (const ElementLine& line : level.elements) {
        if (count >= 2) return count;
        if (equals_ignore_case(line.name(), name)) ++count;
    }
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) {
            count = lines_named(branch.level, name, count);
        }
    }
    return count;
}

// FNV-1a of the name in lower case
std::uint64_t name_hash(std::string_view name) {
    std::uint64_t h = 14695981039346656037ull;
    for (char c : name) {
        h ^= static_cast<unsigned char>(ascii_lower(c));
        h *= 1099511628211ull;
    }
    return h;
}

} // namespace

std::vector<DuplicateName> duplicate_names(const Level& level) {
    std::vector<Branch> branches;
    Lines all;
    all.track = !level.blocks.empty();
    collect(level, branches, all);
    const std::vector<const ElementLine*>& lines = all.lines;
    if (lines.size() < 2) return {};

    // The hashes of the names that more than one line has: an open table of
    // the hashes (0 marks a free slot), as a level can have millions of lines
    std::size_t size = 4;
    while (size < lines.size() + lines.size() / 2 + 1) size *= 2;
    std::vector<std::uint64_t> table(size, 0);
    std::vector<std::uint64_t> repeated;
    for (const ElementLine* line : lines) {
        const std::uint64_t h = name_hash(line->name()) | 1u;
        std::size_t slot = static_cast<std::size_t>(h) & (size - 1);
        while (table[slot] != 0 && table[slot] != h) slot = (slot + 1) & (size - 1);
        if (table[slot] == h) {
            repeated.push_back(h);
        } else {
            table[slot] = h;
        }
    }
    if (repeated.empty()) return {};
    table = {};
    std::sort(repeated.begin(), repeated.end());
    // The lines of those names, by hash, then in netlist order
    std::vector<std::pair<std::uint64_t, std::size_t>> keys;
    for (std::size_t k = 0; k < lines.size(); ++k) {
        const std::uint64_t h = name_hash(lines[k]->name()) | 1u;
        if (std::binary_search(repeated.begin(), repeated.end(), h)) keys.push_back({h, k});
    }
    std::sort(keys.begin(), keys.end());
    // By the netlist order of the later line
    std::vector<std::pair<std::size_t, DuplicateName>> found;
    for (std::size_t begin = 0; begin < keys.size();) {
        std::size_t end = begin + 1;
        while (end < keys.size() && keys[end].first == keys[begin].first) ++end;
        for (std::size_t later = begin + 1; later < end; ++later) {
            const std::size_t b = keys[later].second;
            for (std::size_t earlier = begin; earlier < later; ++earlier) {
                const std::size_t a = keys[earlier].second;
                const std::vector<Branch>& a_chain = all.chains[all.chain(a)];
                const std::vector<Branch>& b_chain = all.chains[all.chain(b)];
                if (!equals_ignore_case(lines[a]->name(), lines[b]->name()) ||
                    exclusive(a_chain, b_chain)) {
                    continue;
                }
                const bool in_branch = !a_chain.empty() || !b_chain.empty();
                found.push_back({b, {lines[b], lines[a], in_branch}});
                break;
            }
        }
        begin = end;
    }
    std::sort(found.begin(), found.end(),
              [](const auto& x, const auto& y) { return x.first < y.first; });
    std::vector<DuplicateName> out;
    for (const auto& item : found) out.push_back(item.second);
    return out;
}

bool named_twice(const Level& level, std::string_view name) {
    return lines_named(level, name, 0) >= 2;
}

} // namespace spice::query
