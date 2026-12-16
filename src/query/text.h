// The text of a statement, read again byte by byte.
//
// The parse tree keeps a value as a number or as a span. The model of the
// queries also needs what the tree does not keep: the token that a number
// was written as, the `key=value` words of a line, the text of a value on
// one line (its `+` lines joined), and the forms of quotes and braces that
// HSPICE rejects. The loader and the resolution of parameters both read
// statements this way.
//
// A statement is read token by token in three ways, all from `next_token`
// (which passes over spaces, comments and the `+` of a next line):
// - `token_at`: a word or a number; a space or a `$` ends it;
// - `positional_token`: a token of an R, C or L line before its
//   `key=value` words: a quoted expression is one token, a `=` also ends a
//   token, and a `key=` word ends the scan;
// - `keywords`, `keyword_before` and `after_eq`: the `key=value` words
//   themselves, where quoted texts and `{...}` groups are passed over.
//
// A place in a text is a byte offset; a range is [start, end).
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace spice::query {

struct TextRange {
    std::size_t start = 0;
    std::size_t end = 0;
};

// ------------------------------------------------- a value on one line

// The text `text` on one line: without the `+` at the start of its lines,
// its `$` comments and the `*` comment lines between its lines.
//
// What HSPICE rejects is kept, so that `quote_fault` finds it: a `$`
// inside quotes with the text after it (there it starts no comment), and,
// on a line of its own, a line inside quotes that is not a `+` line (a
// comment line, a blank line) and a `*` comment line inside open
// parentheses outside quotes. Those lines give the only line breaks of
// the result. Outside quotes, blank lines and `$` comment lines are passed
// over, and `*` comment lines outside parentheses; a `+` line with no
// text is passed over everywhere.
//
// `quoted`: `text` starts inside quotes.
std::string one_line(std::string_view text, bool quoted);

// What HSPICE rejects in the text of a value
enum class QuoteFault {
    None,
    // A line inside quotes that is not a `+` line: a `*` or `$` comment
    // line, a blank line, a line of spaces ("string misses dexter
    // quotation mark"). `quote_fault` also gives it for ParenCommentLine:
    // the text of `one_line` does not tell the two apart.
    CommentLine,
    // A `*` comment line inside open parentheses outside quotes ("Illegal
    // character in statement"). Only `raw_quote_fault` gives it.
    ParenCommentLine,
    // A `$` inside quotes
    Dollar,
};

// The fault of `line`, a text that `one_line` gave: a line break, else a
// `$`.
QuoteFault quote_fault(std::string_view line);

// `quote_fault(one_line(text, quoted))` with no copy of the text, and
// with ParenCommentLine where it applies.
QuoteFault raw_quote_fault(std::string_view text, bool quoted);

// Whether the statement at `start` of `text` has a `{` or a `}` outside
// its `$` comments and its `*` comment lines, also inside quotes: HSPICE
// rejects both.
bool has_braces(std::string_view text, std::size_t start);

// ------------------------------------------- the line of a place, to show

// The byte where the first `count` characters of `text` end: its size
// when it has no more of them.
std::size_t characters_end(std::string_view text, std::size_t count);

// `text`, cut to 120 characters (with `...` after them)
std::string shorten(std::string_view text);

// The line of `text` that holds the byte `at`, trimmed and shortened. A
// place at a line break is on the line that it ends.
std::string line_at(std::string_view text, std::size_t at);

// `line_at` for a list of places that can name one line many times (the
// errors of a statement with many items): the last line is kept, so a
// line is read once.
class LineMemo {
  public:
    // `line_at(text, at)`, where `text` is the text of the file `file`
    const std::string& line_at(std::size_t file, std::string_view text, std::size_t at);

  private:
    bool has_line_ = false;
    std::size_t file_ = 0;
    TextRange span_;
    std::string line_;
};

// ------------------------------------------------------------- numbers

// The number that all of `text` reads as (with a scale factor, or letters
// that HSPICE ignores: `1f`, `10pF`), as the queries read the value of a
// parameter: `2*k` is no number.
bool whole_number(std::string_view text, double& value);

// The count that all of `text` is: digits, after one `+` at most. False
// for any other text, and for a count that does not fit.
bool read_count(std::string_view text, std::size_t& count);

// ------------------------------------------------- the tokens of a line

// Sets `start` to the start of the next token at or after `at` in its
// statement: spaces, `$` comments and line ends with the `+` of the next
// line are passed over, and so are blank lines and `*` comment lines
// before a `+` line. False when the statement ends first.
bool next_token(std::string_view text, std::size_t at, std::size_t& start);

// The next token of the statement at or after `from`. It starts as
// `next_token` says and ends at a space or at a `$`.
bool token_at(std::string_view text, std::size_t from, TextRange& token);

// The next token of the statement at `from`, when all of it reads as the
// number `value`.
bool number_token(std::string_view text, std::size_t from, double value, TextRange& token);

// The token of an R, C or L line that starts first at or after `at`,
// before the first `key=value`. Unlike `token_at`, a quoted expression is
// one token (with its quotes), and an unquoted token also ends at a `=`.
// False when the next token is a `key=` word (`r=5k`, `r = 5k`) or the
// statement ends.
bool positional_token(std::string_view text, std::size_t at, TextRange& token);

// The tokens of `positional_token` from `at`, at most `max` of them
// (`R1 a b rval 0.004 1e-5 r=5k` gives `0.004` and `1e-5` after `rval`).
std::vector<std::string_view> positional_words(std::string_view text, std::size_t at,
                                               std::size_t max);

// The words of the arguments of a source function, on one line (see
// `one_line`): the words between spaces and commas. A `'...'` expression
// and a `(...)` group are one word.
std::vector<std::string_view> argument_words(std::string_view arguments);

// The values of a PWL, from its arguments on one line: the words of
// `argument_words` before a word `R` or a `key=value` word.
std::vector<std::string_view> pwl_values(std::string_view arguments);

// ----------------------------------------------- the `key=value` words

// The text from `from` (after spaces) to the end of its statement: its
// line and the `+` lines after it (blank lines and comment lines between
// them are passed over, as the parser does), without the spaces at its
// end.
TextRange statement_rest(std::string_view text, std::size_t from);

// Sets `value_start` to the byte after the `=` that follows a key which
// ends at `key_end`. False when no `=` follows it.
bool value_start(std::string_view text, std::size_t key_end, std::size_t& value_start);

// The `key=value` words named `key` (in any letter case) of the statement
// that goes on at `from`
struct Keywords {
    TextRange first_key;        // the first `key` word, as the line spells it
    std::size_t last_value = 0; // the byte after the `=` of the last one: its value wins
};

// False when the statement has no `key=` word. Quoted texts, `{...}`
// groups and comments are passed over, and so is the `=` of a comparison
// (`==`, `<=`, `>=`, `!=`).
bool keywords(std::string_view text, std::size_t from, std::string_view key, Keywords& found);

// The word `key` (in any letter case) as the deck writes it right before
// the value token that starts at `at`: `key=value`, with spaces around the
// `=` and a `'` before the value allowed; with `need_equals` false, also
// `key value` (`DC 1`). An empty text when it is not there.
std::string_view keyword_before(std::string_view text, std::size_t at, std::string_view key,
                                bool need_equals);

// Whether the text that starts at `start` is written as `key=value` (a
// `=` before it, also before its quote), not as a bare token. The `=` can
// end the line before the `+` line of the value, with blank lines and
// comment lines between (`r1 1 0 r=` / `+ 5k`).
bool after_eq(std::string_view text, std::size_t start);

} // namespace spice::query
