// How the answers of the tools are written: for a model to read, short, and close to a netlist.
#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace spice::agent {

using Texts = std::vector<std::string>;

// A number as a netlist writes it, `2.5u`. Not a number: `?`
std::string si(double x, int digits = 6);
std::string plain(double x, int digits); // without a scale factor: `0.5`, `1024`
std::string whole(std::uint64_t n);      // `12,345`
// `1 cell`, `2 cells`; `many`: when it is another word, `copies`
std::string count(std::uint64_t n, std::string_view one, std::string_view many = {});
std::string bytes(std::uint64_t n); // `1.03 kB`

std::string joined(const Texts& texts, std::string_view between = ", ");
// The texts that are there, ` (a, b)`; nothing when none is
std::string in_brackets(std::initializer_list<std::string_view> texts);
// The first `most` of them, and that there are more: `a, b …`
std::string first_of(const Texts& texts, std::size_t most, std::string_view between = ", ");
// `a, b; and 3 more`
std::string few_of(const Texts& texts, std::size_t most, std::string_view between = "; ");
// A text with its first letter as a capital one
std::string sentence(std::string text);

// ---- a list that is told in parts

// Whether it has an entry with the number `first`, from 1 on (an empty one has a beginning, too).
// False: `fault` says how many there are
bool starts_in(std::size_t first, std::size_t all, std::string& fault);
// `, 1 to 200 of 1,500`; empty when all are shown
std::string part_text(std::size_t first, std::size_t shown, std::size_t all);

constexpr std::size_t kMostLetters = 30000; // of an answer
// As many of these lines as fit into an answer, beside `others` letters of other things; one at
// least
std::size_t fitting(const Texts& lines, std::size_t others = 5000);

// The lines of an answer, without the empty ones
class Lines {
  public:
    Lines& add(std::string line);
    Lines& add(const Texts& lines);
    bool is_empty() const { return lines_.empty(); }
    const Texts& lines() const { return lines_; }
    std::string text() const { return joined(lines_, "\n"); }

  private:
    Texts lines_;
};

// The text when it is no longer than an answer can be, or its beginning
std::string cut(std::string text);

} // namespace spice::agent
