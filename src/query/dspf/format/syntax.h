// The syntax of a DSPF line, as the reader reads it: the kind of a line
// (`Kind`), the fields of its `*|` records, the words of an R or C line
// and its value, and the header characters (`Chars`).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace spice::query::dspf {

// The characters of a file, each as its UTF-8 text
struct Chars {
    // `*|DIVIDER`: between the levels of a hierarchical name
    std::string divider = "/";
    // `*|DELIMITER`: between an instance name and a pin name
    std::string delimiter = ":";
};

// The letter of an R or C line
enum class RcLetter : std::uint8_t { R, C };

// The kind of a line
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

    // A statement for the parser: not a comment, a blank line or a `+`
    // line
    bool is_statement() const { return type == Type::Dot || type == Type::Element; }
    // An R or C line
    bool is_rc() const { return type == Type::Element && (letter == 'r' || letter == 'c'); }
    RcLetter rc_letter() const { return letter == 'r' ? RcLetter::R : RcLetter::C; }
};

// The kind of the line `body`
Kind kind_of(std::string_view body);

// A record of a block that names a node: `*|P`, `*|I` or `*|S`
enum class NodeRecord : std::uint8_t { P, I, S };

// A `*|` record, as the reader reads it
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

// The record whose text after `*|` is `text`
Record record_of(std::string_view text);

// Sets `node` to the first name of a `*|P`, `*|I` or `*|S` record (`rest`
// is after the keyword).
bool record_node(std::string_view rest, std::string_view& node);

// The `*|I` record whose text after `*|I` is `rest`:
// `(<instance><delimiter><pin> <instance> <pin> <type> ...)`. The second
// and third fields give the instance and the pin; a record with fewer
// fields splits the first at its last `delimiter`.
bool inst_pin(std::string_view rest, std::string_view delimiter, std::string_view& instance,
              std::string_view& pin);

// Adds to `ports` the ports among the words of `text`, the text of a
// `.SUBCKT` line after its name or of one of its `+` lines: the words
// before the first `name=value`. False once a parameter is reached (no
// port follows).
bool ports_in(std::string_view text, std::vector<std::string>& ports);

// A `.` word that starts a definition, and one that ends it
bool is_subckt(std::string_view word);
bool is_ends(std::string_view word);

// Sets `word` to the next word of `text` (words are split at the white
// space of Unicode) and moves `text` after it. False when there is none.
bool next_word(std::string_view& text, std::string_view& word);

// The words of an R or C line before its `$` comment
std::vector<std::string_view> rc_words(std::string_view line);

// The name and the two nodes of an R or C line (before its `$` comment),
// and the words after them
struct RcWords {
    std::string_view name;
    std::string_view nodes[2];
    std::string_view rest;
};

// Sets `words` to the words of `line`, when it has a name and two nodes.
bool read_rc_words(std::string_view line, RcWords& words);

// Sets `value` to the value of the line of `words`, as an element of
// letter `letter`: the word after `r=` (`c=`), else the first word that
// is no `name=value` (`R1 a b 10`, `R1 a b r=10`, `C1 a b '1f'`). False
// when the word is not one number (an expression, a parameter name).
bool rc_value(const RcWords& words, RcLetter letter, double& value);

// Sets `value` to the number that the value word `word` reads as (quotes
// removed), as the parameter of an element reads it.
bool plain_number(std::string_view word, double& value);

} // namespace spice::query::dspf
