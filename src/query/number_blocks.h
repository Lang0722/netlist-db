// Rows of numbers as blocks, each with a few variables: the numbers of the 12,800 registers of ten
// equal tiles are one block. patterns.h reads the numbers out of names, and writes the blocks.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace spice::query {

// One variable of a block: how each number of a row changes when it goes up by one, and where it
// goes from the first row: 0, 1, 2, 3 or 0, 3, 4, 9
struct Dimension {
    std::vector<std::int64_t> step; // by column
    std::vector<std::int64_t> offsets;

    bool operator==(const Dimension& other) const {
        return step == other.step && offsets == other.offsets;
    }
};

// Each setting of the variables is one row. The outer variable comes first.
struct NumberBlock {
    std::size_t first = 0; // its first row, in the table
    std::vector<Dimension> dimensions;

    std::size_t rows() const {
        std::size_t rows = 1;
        for (const Dimension& d : dimensions) rows *= d.offsets.size();
        return rows;
    }
};

// Rows of as many numbers each, in one list
class NumberTable {
  public:
    // The last `fixed` numbers of a row are the same in all rows of a block.
    NumberTable(std::size_t columns, std::size_t fixed) : columns_(columns), fixed_(fixed) {}

    void add(const std::vector<std::int64_t>& row) {
        values_.insert(values_.end(), row.begin(), row.end());
        ++rows_;
    }

    std::size_t rows() const { return rows_; }
    std::size_t columns() const { return columns_; }
    const std::int64_t* row(std::size_t k) const { return values_.data() + k * columns_; }

    // The rows as blocks, each row in one of them, in the order of the numbers. A block has
    // `fewest` rows or more, or one; six or more when a number of it needs two variables.
    std::vector<NumberBlock> blocks(std::size_t fewest) const;

  private:
    bool comes_first(std::size_t a, std::size_t b) const;
    bool direction(const NumberBlock& a, const NumberBlock& b, const std::vector<std::size_t>& order,
                   Dimension& found) const;
    std::vector<NumberBlock> joined(std::vector<NumberBlock> blocks,
                                    const std::vector<std::size_t>& order) const;

    std::size_t columns_;
    std::size_t fixed_;
    std::size_t rows_ = 0;
    std::vector<std::int64_t> values_;
};

} // namespace spice::query
