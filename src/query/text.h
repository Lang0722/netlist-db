// The text of a statement, read again byte by byte: what the parse tree does
// not keep (the token a number was written as, the `key=value` words, a value
// on one line, the quote and brace forms that HSPICE rejects).
//
// Three token readers, all built on `next_token` (which passes over spaces,
// comments and the `+` of a next line):
// - `token_at`: a space or a `$` ends a token;
// - `positional_token`: the tokens of an R, C or L line before its `key=value`
//   words (a quoted expression is one token, a `=` also ends one);
// - `keywords`, `keyword_before`, `after_eq`: the `key=value` words, passing
//   over quoted texts and `{...}` groups.
// A place is a byte offset; a range is [start, end).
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

// `text` on one line: without the `+` of its lines, its `$` comments and the
// `*` comment lines between its lines. What HSPICE rejects is kept for
// `quote_fault`: a `$` inside quotes (it starts no comment there), and, as the
// only line breaks of the result, a non-`+` line inside quotes and a `*`
// comment line inside open parentheses. `quoted`: `text` starts inside quotes.
std::string one_line(std::string_view text, bool quoted);

// What HSPICE rejects in the text of a value
enum class QuoteFault {
    None,
    // A non-`+` line inside quotes ("string misses dexter quotation mark").
    // `quote_fault` also gives it for ParenCommentLine: `one_line` does not
    // tell the two apart.
    CommentLine,
    // A `*` comment line inside open parentheses outside quotes ("Illegal
    // character in statement"). Only `raw_quote_fault` gives it.
    ParenCommentLine,
    Dollar, // a `$` inside quotes
};

// The fault of a text that `one_line` gave: a line break, else a `$`.
QuoteFault quote_fault(std::string_view line);

// `quote_fault(one_line(text, quoted))` with no copy of the text, and
// with ParenCommentLine where it applies.
QuoteFault raw_quote_fault(std::string_view text, bool quoted);

// Whether the statement at `start` has a `{` or `}` outside its comments
// (also inside quotes): HSPICE rejects both.
bool has_braces(std::string_view text, std::size_t start);

// ------------------------------------------- the line of a place, to show

// The byte where the first `count` characters of `text` end (at most its size)
std::size_t characters_end(std::string_view text, std::size_t count);

// `text`, cut to 120 characters (with `...` after them)
std::string shorten(std::string_view text);

// The line that holds the byte `at`, trimmed and shortened. A line break
// belongs to the line it ends.
std::string line_at(std::string_view text, std::size_t at);

// `line_at` that remembers the last line, for places that name one line many
// times (the errors of a statement with many items).
class LineMemo {
  public:
    // `text` is the text of the file `file`
    const std::string& line_at(std::size_t file, std::string_view text, std::size_t at);

  private:
    bool has_line_ = false;
    std::size_t file_ = 0;
    TextRange span_;
    std::string line_;
};

// ------------------------------------------------------------- numbers

// The number that all of `text` reads as, with a scale factor or ignored
// letters (`1f`, `10pF`); `2*k` is no number.
bool whole_number(std::string_view text, double& value);

// Digits after at most one `+`; false for any other text or an overflow.
bool read_count(std::string_view text, std::size_t& count);

// ------------------------------------------------- the tokens of a line

// Sets `start` to the next token at or after `at` in its statement, passing
// over spaces, `$` comments, line ends with the `+` of the next line, and
// blank or `*` comment lines before a `+` line. False when the statement ends.
bool next_token(std::string_view text, std::size_t at, std::size_t& start);

// The next token at or after `from`; it ends at a space or a `$`.
bool token_at(std::string_view text, std::size_t from, TextRange& token);

// The next token at `from`, when all of it reads as the number `value`
bool number_token(std::string_view text, std::size_t from, double value, TextRange& token);

// The next token of an R, C or L line at or after `at`, before its first
// `key=value`. A quoted expression is one token (with its quotes); an unquoted
// one also ends at a `=`. False at a `key=` word (`r=5k`, `r = 5k`) or the end.
bool positional_token(std::string_view text, std::size_t at, TextRange& token);

// The tokens of `positional_token` from `at`, at most `max` of them
// (`R1 a b rval 0.004 1e-5 r=5k` gives `0.004` and `1e-5` after `rval`).
std::vector<std::string_view> positional_words(std::string_view text, std::size_t at,
                                               std::size_t max);

// The words between spaces and commas of the arguments of a source function
// (on one line). A `'...'` expression and a `(...)` group are one word.
std::vector<std::string_view> argument_words(std::string_view arguments);

// The values of a PWL: the `argument_words` before an `R` or `key=value` word
std::vector<std::string_view> pwl_values(std::string_view arguments);

// ----------------------------------------------- the `key=value` words

// From `from` (after spaces) to the end of its statement, over its `+` lines,
// without trailing spaces.
TextRange statement_rest(std::string_view text, std::size_t from);

// Sets `value_start` after the `=` that follows a key ending at `key_end`.
bool value_start(std::string_view text, std::size_t key_end, std::size_t& value_start);

// The `key=value` words named `key` (any letter case) of a statement
struct Keywords {
    TextRange first_key;        // the first `key` word, as the line spells it
    std::size_t last_value = 0; // the byte after the `=` of the last one: its value wins
};

// False when the statement has no `key=` word. Quoted texts, `{...}` groups,
// comments and comparisons (`==`, `<=`, `>=`, `!=`) are passed over.
bool keywords(std::string_view text, std::size_t from, std::string_view key, Keywords& found);

// The word `key` (any case) as written right before the value token at `at`:
// `key=value`, with spaces around the `=` and a `'` before the value allowed;
// with `need_equals` false, also `key value` (`DC 1`). Empty when absent.
std::string_view keyword_before(std::string_view text, std::size_t at, std::string_view key,
                                bool need_equals);

// Whether the text at `start` is a `key=value` value (a `=` before it or its
// quote), also across a line break (`r1 1 0 r=` / `+ 5k`).
bool after_eq(std::string_view text, std::size_t start);

} // namespace spice::query
