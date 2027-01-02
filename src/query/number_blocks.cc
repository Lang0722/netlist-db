#include "query/number_blocks.h"

#include <algorithm>
#include <numeric>
#include <utility>

namespace spice::query {

namespace {

using std::size_t;

constexpr size_t kFewestMixed = 6; // where a number needs two variables: fewer are by chance
constexpr size_t kMostVariables = 4;
constexpr size_t kMostPieces = 40; // of the numbers of a variable, in one block

// Whether two variables change one number
bool is_mixed(const NumberBlock& block) {
    if (block.dimensions.size() < 2) return false;
    for (size_t column = 0; column < block.dimensions[0].step.size(); ++column) {
        size_t uses = 0;
        for (const Dimension& d : block.dimensions) uses += d.step[column] != 0 ? 1 : 0;
        if (uses > 1) return true;
    }
    return false;
}

// `first` of these blocks is a place in the sorted rows.
void add_shown(NumberBlock block, size_t fewest, std::vector<NumberBlock>& shown) {
    const size_t needed = is_mixed(block) ? std::max(kFewestMixed, fewest) : fewest;
    if (block.dimensions.empty() || block.rows() >= needed) {
        shown.push_back(std::move(block));
        return;
    }
    const size_t count = block.dimensions[0].offsets.size();
    block.dimensions.erase(block.dimensions.begin());
    const size_t each = block.rows();
    for (size_t k = 0; k < count; ++k) {
        add_shown(block, fewest, shown);
        block.first += each;
    }
}

// Where the variable goes up by another number than before, a new piece starts.
size_t piece_end(const std::vector<std::int64_t>& offsets, size_t pieces) {
    size_t k = 0;
    for (size_t piece = 0; piece < pieces && k < offsets.size(); ++piece) {
        const size_t first = k++;
        while (k < offsets.size() &&
               offsets[k] - offsets[k - 1] == offsets[first + 1] - offsets[first]) {
            ++k;
        }
    }
    return k;
}

// A variable with many pieces gives more than one block: a line that nobody can read helps nobody.
void add_pieces(NumberBlock block, size_t d, std::vector<NumberBlock>& made) {
    for (; d < block.dimensions.size(); ++d) {
        const size_t end = piece_end(block.dimensions[d].offsets, kMostPieces);
        if (end == block.dimensions[d].offsets.size()) continue;
        NumberBlock rest = block;
        size_t each = 1;
        for (size_t k = d + 1; k < block.dimensions.size(); ++k) {
            each *= block.dimensions[k].offsets.size();
        }
        block.dimensions[d].offsets.resize(end);
        std::vector<std::int64_t>& offsets = rest.dimensions[d].offsets;
        offsets.erase(offsets.begin(), offsets.begin() + static_cast<std::ptrdiff_t>(end));
        const std::int64_t first = offsets[0];
        for (std::int64_t& offset : offsets) offset -= first;
        rest.first += end * each;
        add_pieces(block, d + 1, made);
        add_pieces(std::move(rest), d, made);
        return;
    }
    made.push_back(std::move(block));
}

} // namespace

bool NumberTable::comes_first(size_t a, size_t b) const {
    const std::int64_t* x = row(a);
    const std::int64_t* y = row(b);
    for (size_t k = columns_ - fixed_; k < columns_; ++k) {
        if (x[k] != y[k]) return x[k] < y[k];
    }
    for (size_t k = 0; k + fixed_ < columns_; ++k) {
        if (x[k] != y[k]) return x[k] < y[k];
    }
    return a < b;
}

// From one block to the next, as a step with no common factor, and how often it goes (the last of
// `found.offsets`). False when they are not alike, or say the same.
bool NumberTable::direction(const NumberBlock& a, const NumberBlock& b,
                            const std::vector<size_t>& order, Dimension& found) const {
    const std::int64_t* from = row(order[a.first]);
    const std::int64_t* to = row(order[b.first]);
    for (size_t k = columns_ - fixed_; k < columns_; ++k) {
        if (from[k] != to[k]) return false;
    }
    if (a.dimensions != b.dimensions) return false;
    found.step.resize(columns_ - fixed_);
    std::int64_t factor = 0;
    for (size_t k = 0; k < found.step.size(); ++k) {
        found.step[k] = to[k] - from[k];
        factor = std::gcd(factor, found.step[k]);
    }
    if (factor == 0) return false;
    for (std::int64_t& step : found.step) step /= factor;
    found.offsets.assign({0, factor});
    return true;
}

// The blocks that follow each other in one direction become one, with a variable more.
std::vector<NumberBlock> NumberTable::joined(std::vector<NumberBlock> blocks,
                                             const std::vector<size_t>& order) const {
    std::vector<NumberBlock> made;
    Dimension all, next, after;
    for (size_t k = 0; k < blocks.size();) {
        size_t count = 1;
        if (k + 1 < blocks.size() && direction(blocks[k], blocks[k + 1], order, all)) {
            count = 2;
            while (k + count < blocks.size() &&
                   direction(blocks[k + count - 1], blocks[k + count], order, next) &&
                   next.step == all.step) {
                all.offsets.push_back(all.offsets.back() + next.offsets[1]);
                ++count;
            }
            // Two are left alone when the second one starts more of them.
            if (count == 2 && k + 3 < blocks.size() &&
                direction(blocks[k + 1], blocks[k + 2], order, next) &&
                direction(blocks[k + 2], blocks[k + 3], order, after) && next.step == after.step) {
                count = 1;
            }
        }
        made.push_back(std::move(blocks[k]));
        if (count > 1) made.back().dimensions.insert(made.back().dimensions.begin(), all);
        k += count;
    }
    return made;
}

std::vector<NumberBlock> NumberTable::blocks(size_t fewest) const {
    std::vector<size_t> order(rows_);
    std::iota(order.begin(), order.end(), size_t{0});
    std::sort(order.begin(), order.end(), [this](size_t a, size_t b) { return comes_first(a, b); });
    std::vector<NumberBlock> blocks(rows_);
    for (size_t k = 0; k < rows_; ++k) blocks[k].first = k;
    for (size_t level = 0; level < kMostVariables; ++level) {
        const size_t before = blocks.size();
        blocks = joined(std::move(blocks), order);
        if (blocks.size() == before) break;
    }
    std::vector<NumberBlock> shown, made;
    for (NumberBlock& block : blocks) add_shown(std::move(block), fewest, shown);
    for (NumberBlock& block : shown) add_pieces(std::move(block), 0, made);
    for (NumberBlock& block : made) block.first = order[block.first];
    return made;
}

} // namespace spice::query
