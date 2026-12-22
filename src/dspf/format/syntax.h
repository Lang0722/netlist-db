// The syntax of a DSPF line, as the reader reads it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace spice::dspf {

// Each as its UTF-8 text
struct Chars {
    std::string divider = "/";   // `*|DIVIDER`: between levels of a name
    std::string delimiter = ":"; // `*|DELIMITER`: between instance and pin
};

enum class RcLetter : std::uint8_t { R, C };

struct Kind {
    enum class Type : std::uint8_t {
        Blank,
        Record,  // a `*|` record: `text` is what follows the `*|`
        Comment, // another `*` line
        Plus,    // a `+` line
        Dollar,  // a `$` line
        Dot,     // a `.` line: `text` is the line, `word` its first word
        Element, // an element line: `text` is the line
    };
    Type type = Type::Blank;
    std::string_view text;
    std::string_view word;
    // Comment: the line holds `Instance Section`, which ends a block
    bool section = false;
    char letter = 0; // Element: its first letter, in lower case

    bool is_statement() const { return type == Type::Dot || type == Type::Element; }
    bool is_rc() const { return type == Type::Element && (letter == 'r' || letter == 'c'); }
    RcLetter rc_letter() const { return letter == 'r' ? RcLetter::R : RcLetter::C; }
};

Kind kind_of(std::string_view body);

enum class NodeRecord : std::uint8_t { P, I, S };

struct Record {
    enum class Type : std::uint8_t {
        Net,       // `*|NET <name> <total cap>`: starts a block
        Divider,   // `*|DIVIDER <c>`: a header character
        Delimiter, // `*|DELIMITER <c>`
        Node,      // `*|P`, `*|I` or `*|S`
        Other,     // any other record (`*|DSPF`, `*|DESIGN`, a `*|NET` with no name)
    };
    Type type = Type::Other;
    std::string_view name; // Net
    bool has_total_cap = false;
    double total_cap = 0;
    std::string_view character; // Divider, Delimiter
    NodeRecord node = NodeRecord::P;
    std::string_view rest; // Node: the text after the keyword
};

// `text`: after the `*|`
Record record_of(std::string_view text);

// The first name of a `*|P`, `*|I` or `*|S` record; `rest` is after the
// keyword.
bool record_node(std::string_view rest, std::string_view& node);

// `rest`: `(<instance><delimiter><pin> <instance> <pin> <type> ...)`. The
// second and third fields give the instance and the pin; with fewer fields
// the first is split at its last `delimiter`.
bool inst_pin(std::string_view rest, std::string_view delimiter, std::string_view& instance,
              std::string_view& pin);

// `text`: a `.SUBCKT` line after its name, or a `+` line. The ports are the
// words before the first `name=value`; false once one is reached.
bool ports_in(std::string_view text, std::vector<std::string>& ports);

// A `.` word that starts a definition, and one that ends it
bool is_subckt(std::string_view word);
bool is_ends(std::string_view word);

// Split at Unicode white space; moves `text` after the word.
bool next_word(std::string_view& text, std::string_view& word);

// The words of an R or C line before its `$` comment
std::vector<std::string_view> rc_words(std::string_view line);

// Before the `$` comment
struct RcWords {
    std::string_view name;
    std::string_view nodes[2];
    std::string_view rest;
};

// False when the line has no name and two nodes
bool read_rc_words(std::string_view line, RcWords& words);

// The value as written: the word after `r=` (`c=`), else the first that is
// no `name=value` (`R1 a b 10`, `C1 a b '1f'`); empty when there is none
std::string_view rc_value_word(const RcWords& words, RcLetter letter);
// False when it is not one number
bool rc_value(const RcWords& words, RcLetter letter, double& value);

// Quotes removed, as an element parameter reads it
bool plain_number(std::string_view word, double& value);

} // namespace spice::dspf
