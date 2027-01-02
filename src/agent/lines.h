// An element, a check, and transistors that have to match, each as a line of an answer. They are
// read from the answers of the Navigator (view/navigator.h).
#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "agent/bench.h"
#include "agent/words.h"

namespace spice::agent {

// `800n`, also where the line has `8e-07`; of a formula both, `'2*wn'=800n` or `wn=400n`, or the
// formula alone if nobody can calculate it. `2u (written as 4u)`: the value of a level above wins
// (`parhier=global`)
std::string value_text(const Value& written, const Value& calculated);

// ---- an element, as `children`, `element`, `around` and `devices` tell it

// `nmos`, `resistor`, `block`: also of a cell of a PDK that stands for one device
std::string kind_of(const Value& element);
// `d=out g=in s=tail b=vss nch w=10u l=200n | saturation id=20u …`
std::string about(const Value& element);
std::string line_of(const Value& element); // with its name

// Some elements of one level
class Elements {
  public:
    // `file`: that of the level; empty: the netlist itself
    Elements(Bench& bench, std::string file) : bench_(bench), file_(std::move(file)) {}

    void add(const Value& element) { all_.push_back(&element); }
    void add(const std::vector<Value>& elements) {
        for (const Value& one : elements) add(one);
    }
    // In the order of the netlist, if all of them are in the file of the level
    void sort();
    std::size_t size() const { return all_.size(); }
    const Value& operator[](std::size_t k) const { return *all_[k]; }

    // `60 MN0 d=tail g=vbn …`, with its line in that file
    std::string line(std::size_t k) const;
    // A sentence, if values of the layout were left out of one of these lines
    std::string left_out(std::size_t from, std::size_t to) const;
    // Adds those from the `first` one on, as many as an answer has room for, behind a line that
    // begins with `words` and says which ones they are. False: there are not so many
    bool write(Lines& lines, std::size_t first, const std::string& words, std::string& fault) const;
    // Whether one of these lines has an operating point
    bool has_point(std::size_t from, std::size_t to) const;

  private:
    Bench& bench_;
    std::string file_;
    std::vector<const Value*> all_;
};

// ---- the others

// The top cells of a netlist that only defines cells, `inv (2 transistors)`, the largest first.
// `top`: the answer to `children` for its top level
Texts top_cells(const Value& top);

// `To match: Current mirror MP3 : MP4 = 1 : 1; …`, of `matches` in an answer to `children`; empty
// when there are none. `is_wanted`: whether an element is in the part that is asked for
std::string to_match(const Value& matches,
                     const std::function<bool(const std::string& element)>& is_wanted = {});
// The kind of a check in words: `open gate`
std::string check_kind(std::string kind);
// A check, with its place
std::string check_line(const Value& check, const Bench& bench);
// `Voltages: out=900m tail=144u`, of the nets in an answer to `children` or `around`
std::string volts_text(const Value& volts);
// The checks that stand in the cell of `level`, an answer to `children`, without those below it.
// `is_wanted`: only some of them
Texts checks_here(const Value& checks, const Value& level, const Bench& bench,
                  const std::function<bool(const Value& check)>& is_wanted = {});
// What is wrong with the pins of a block is found in the level above it, where its line is. `path`:
// of the block; `checks`: of it and all below
Texts checks_of_line(const Value& checks, const std::string& path, const Bench& bench);
// `1 error, 2 warnings, 0 notes`, and all of these
std::string found_text(const Value& checks);
std::uint64_t found_count(const Value& checks);

} // namespace spice::agent
