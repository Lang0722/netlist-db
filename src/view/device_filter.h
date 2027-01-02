// What is asked of the devices of a netlist, as a designer types it: `nch l<40n m>=2 net=vout`. A
// word alone is a part of a name, a model, a type or a cell. All of it must hold.
#pragma once

#include <cmath>
#include <string>
#include <string_view>
#include <vector>

namespace spice::view {

struct Condition {
    // What it is about: a word, a text of the device, a number of it, a value of its operating
    // point, or (Other) what the netlist has under this name, a pin or a parameter
    enum class About { Word, Name, Model, Cell, Type, Region, Path, Net, Size, AtPoint, Other };
    enum class Is { Equal, Different, Less, More, AtMost, AtLeast };

    About about = About::Word;
    Is is = Is::Equal;
    std::string name;    // in lower case: `gm/id`; empty for a word
    std::string value;   // as it is typed
    double number = NAN; // that the value is

    bool has_number() const { return !std::isnan(number); }
    // `<` and the others that only a number can have
    bool is_of_numbers() const { return is != Is::Equal && is != Is::Different; }
    // Whether a number holds it
    bool holds(double x) const;
    // Whether a text is the value, or fits it where that has `*` or `?`. (`!=` turns it round)
    bool is_same(std::string_view text) const;
    bool is_part_of(std::string_view text) const;
};

// False: `fault` says what cannot be understood
bool read_filter(std::string_view text, std::vector<Condition>& all, std::string& fault);

} // namespace spice::view
