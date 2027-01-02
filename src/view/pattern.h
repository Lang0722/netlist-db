// A name with letters that are left open: `*` stands for any text, `?` for one character. Large
// and small letters are the same.
#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

namespace spice::view {

inline bool is_pattern(std::string_view text) {
    return text.find_first_of("*?") != std::string_view::npos;
}
bool fits_pattern(std::string_view name, std::string_view pattern);

// The same for a name that grows, as a path does on the way down. A pattern without open letters is
// a name.
class PatternFit {
  public:
    // (`pattern` must outlive this)
    explicit PatternFit(std::string_view pattern);

    void add(std::string_view text); // behind what the name has so far
    bool fits() const { return has_[pattern_.size()]; }
    bool can_fit() const; // with some text behind it, or with none
    // Two names with the same key fit with the same texts behind them
    void add_key(std::vector<std::uint32_t>& key) const;

  private:
    void skip_stars();

    std::string_view pattern_;
    std::vector<bool> has_; // by length: whether the name fits so much of the pattern
};

} // namespace spice::view
