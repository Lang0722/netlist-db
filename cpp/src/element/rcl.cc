// R, C and L lines: two nodes, then a model name and a value in the orders
// that each element reads, the numbers after the value (`tc1`, `tc2`) and
// `key=value` parameters.
//
//     R1 a b 1k                  value
//     R1 a b rmod 1k             model, then value
//     L1 a b 1n lmod             value, then model: only L reads it
//     R1 a b rmod r=1k tc1=0.1   the value as the `r=` parameter
//     R1 a b 1k 0.1 0.2          value, tc1, tc2
#include <string_view>
#include <vector>

#include "element/families.h"
#include "element/shared.h"
#include "scan/items.h"
#include "scan/number.h"
#include "scan/separators.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// What tells R, C and L lines apart
struct RclForm {
    string_view key;     // the letter of the element: `r`, `c` or `l`
    string_view element; // names the element in an error: `a resistor`
    // R and C read only "model, then value". L reads both orders.
    bool model_first;
    // What HSPICE does with "value, then model" when `model_first`
    string_view otherwise;
};

constexpr RclForm kResistor = {"r", "a resistor", true,
                               "reads the value as a third node and rejects the line"};
constexpr RclForm kCapacitor = {
    "c", "a capacitor", true, "does not read the value in this order and uses a capacitance of 0"};
constexpr RclForm kInductor = {"l", messages::kAnInductor, false, ""};

// What a word after the nodes of an R, C or L line can be
enum class Word {
    // A model name: one word of letters, digits, `_`, `.` and `:` that does
    // not start with a digit, not in quotes (`rmod`, `nch.1`).
    Name,
    // A name that starts with a digit: such a word that is not a number
    // (`2n7002`), or a number with other letters after its scale
    // (`5vnmos`, `2umos`, `10pF`). HSPICE rejects it as a model name.
    DigitFirst,
    // An expression without quotes that is not one word (`rmod-1`, `x*2`):
    // a value, or a name with a character that a model name does not have.
    Other,
    // One number with at most one scale (`2u`, `1e-6`), or an expression
    // in quotes.
    Value,
};

bool is_model_name_char(char32_t c) {
    return is_alphanumeric(c) || c == '_' || c == '.' || c == ':';
}

bool is_exact_number(string_view text) {
    ScannedNumber n;
    return scan_number(text, n) && n.exact && n.len == text.size();
}

Word word_kind(string_view text, const Value& value) {
    if (value.is_number()) return is_exact_number(text) ? Word::Value : Word::DigitFirst;
    if (text.empty() || text.front() == '\'') return Word::Value;
    for (std::size_t k = 0; k < text.size();) {
        Char ch = first_char(text.substr(k));
        if (!is_model_name_char(ch.code)) return Word::Other;
        k += ch.len;
    }
    return is_ascii_digit(text.front()) ? Word::DigitFirst : Word::Name;
}

// A word that is not the key of a `key=value` parameter (`r` in `r=1k` is
// a key), with its text.
bool read_bare_word(Cursor& c, TextValue& word) {
    Cursor at = c;
    if (!read_text_value(at, word) || eq_follows(at)) return false;
    c = at;
    return true;
}

// The items after the nodes of an R, C or L line, as read
struct RclItems {
    // The bare words before the first `key=value` parameter
    std::vector<TextValue> words;
    // The value of the parameter of the element's letter (`r=`; the last
    // one wins), when there is one
    Value keyword;
    // The other `key=value` parameters
    std::vector<KeyValue> params;
};

// Reads the items after the first word: more words (only when there is a
// first word), then the `key=value` parameters.
void read_items(const Cursor& line, Cursor& c, const RclForm& form, RclItems& items) {
    bool words_can_follow = !items.words.empty();
    while (!nothing_follows(c.rest)) {
        TextValue word;
        if (words_can_follow &&
            read_after_sep(c, [&](Cursor& at) { return read_bare_word(at, word); })) {
            items.words.push_back(word);
            continue;
        }
        KeyValue kv;
        if (!read_after_sep(c, [&](Cursor& at) { return read_name_value(at, kv); })) return;
        words_can_follow = false;
        if (equals_ignore_case(text_at(line, kv.key), form.key)) {
            items.keyword = kv.value;
        } else {
            items.params.push_back(kv);
        }
    }
}

// Tells which words of an R, C or L line are the model name, the value and
// the numbers after the value, and reports the words that fit no place.
class RclWords {
  public:
    RclWords(const Cursor& line, const RclForm& form, Failure& failure)
        : line_(line), form_(form), failure_(failure) {}

    // Sets the model, the value and the numbers after the value of `out`
    // from `words`. `has_keyword`: the line has the parameter of the
    // element's letter (`r=`), which gives the value.
    bool place(const std::vector<TextValue>& words, bool has_keyword, Passive& out) {
        // The index of the first number after the value
        std::size_t rest = words.size();
        if (words.empty()) {
            // no model and no value
        } else if (words.size() == 1 && !has_keyword) {
            out.value = words[0].value; // one word alone is the value
        } else if (words.size() == 1) {
            if (!before_keyword(words[0], out)) return false;
        } else {
            if (!first_two(words[0], words[1], out, rest)) return false;
        }
        out.positional.assign(words.begin() + static_cast<std::ptrdiff_t>(rest), words.end());
        return check_numbers(out.positional);
    }

  private:
    string_view text(Span span) const { return text_at(line_, span); }

    // The one word before `r=`: a name there is the model; a number or an
    // expression there is a value that `r=` replaces.
    bool before_keyword(const TextValue& word, Passive& out) {
        switch (word_kind(text(word.text), word.value)) {
        case Word::Name:
            out.model = word.text;
            return true;
        case Word::DigitFirst:
            return not_model(word, true);
        case Word::Other:
        case Word::Value:
            out.value = word.value;
            return true;
        }
        return true;
    }

    // The model name and the value from the first two words. `rest` is
    // set to the index of the first number after the value: 2, or 1 when
    // the second word is that number.
    bool first_two(const TextValue& first, const TextValue& second, Passive& out,
                   std::size_t& rest) {
        rest = 2;
        Word first_kind = word_kind(text(first.text), first.value);
        if (first_kind == Word::Name) {
            out.model = first.text;
            out.value = second.value;
            return true;
        }
        if (first_kind == Word::DigitFirst) return not_model(first, true);

        // The first word is a value.
        switch (word_kind(text(second.text), second.value)) {
        case Word::DigitFirst:
            // A word right after the value, with no model name before it:
            // for R and C the place of `tc1`, for L of the model name.
            return failure_.at_word(
                messages::digit_first_model(form_.element, text(second.text), true, true),
                second.text);
        case Word::Name:
            if (form_.model_first) {
                return failure_.at_word(messages::value_then_model(form_.element,
                                                                   text(second.text),
                                                                   form_.otherwise),
                                        second.text);
            }
            out.model = second.text;
            out.value = first.value;
            return true;
        case Word::Other:
        case Word::Value:
            // `rmod-1 2k`: a model name with a character that model names
            // do not have, or an expression value without quotes
            if (first_kind == Word::Other) return not_model(first, false);
            out.value = first.value;
            rest = 1;
            return true;
        }
        return true;
    }

    // The numbers after the value: each is a number or an expression in
    // quotes, and there are no more of them than `tc1` and `tc2`.
    bool check_numbers(const std::vector<TextValue>& numbers) {
        for (const TextValue& n : numbers) {
            if (n.value.is_number() || starts_with(text(n.text), '\'')) continue;
            return failure_.at_word(
                messages::bad_positional(form_.element, text(n.text), messages::kRclNames),
                n.text);
        }
        std::size_t most = messages::kRclNames.count;
        if (numbers.size() > most) {
            return failure_.at_word(messages::too_many_values(form_.element, numbers.size(),
                                                              messages::kRclNames, "its value"),
                                    numbers[most].text);
        }
        return true;
    }

    // The first word, in the place of the model name (before a value or
    // `r=`), is not a model name.
    bool not_model(const TextValue& word, bool digit_first) {
        return failure_.at_word(
            messages::not_model_name(form_.element, text(word.text), digit_first), word.text);
    }

    const Cursor& line_;
    const RclForm& form_;
    Failure& failure_;
};

bool read_rcl(const Cursor& line, Cursor& c, const RclForm& form, Passive& out,
              Failure& failure) {
    if (!read_two_nodes(c, out.n1, out.n2)) return failure.syntax(c);

    RclItems items;
    TextValue first;
    if (read_after_sep(c, [&](Cursor& at) { return read_bare_word(at, first); })) {
        if (nothing_follows(c.rest)) {
            // the common `R1 a b 1k`
            out.value = first.value;
            return true;
        }
        items.words.push_back(first);
    }
    read_items(line, c, form, items);

    RclWords words(line, form, failure);
    if (!words.place(items.words, items.keyword.is_set(), out)) return false;
    if (items.keyword.is_set()) out.value = items.keyword;
    out.word_and_key = items.keyword.is_set() && !items.words.empty();
    if (!out.value.is_set() && items.params.empty()) {
        return no_value(c, form.element, form.key, failure);
    }
    out.params = std::move(items.params);
    return true;
}

} // namespace

void read_rcl_words(std::string_view text, const Passive& line, char letter,
                    std::vector<TextValue>& words, Value& keyword) {
    const RclForm& form = letter == 'r' ? kResistor : letter == 'c' ? kCapacitor : kInductor;
    // (the words start after the second node)
    std::size_t start = line.n2.end();
    Cursor c{text.substr(start), start, line.n2.line};
    const Cursor base = c;
    RclItems items;
    TextValue first;
    if (read_after_sep(c, [&](Cursor& at) { return read_bare_word(at, first); })) {
        items.words.push_back(first);
    }
    read_items(base, c, form, items);
    words = std::move(items.words);
    keyword = items.keyword;
}

bool read_resistor(const Cursor& line, Cursor& c, Passive& r, Failure& failure) {
    return read_rcl(line, c, kResistor, r, failure);
}

bool read_capacitor(const Cursor& line, Cursor& c, Passive& cap, Failure& failure) {
    return read_rcl(line, c, kCapacitor, cap, failure);
}

bool read_inductor(const Cursor& line, Cursor& c, Passive& l, Failure& failure) {
    return read_rcl(line, c, kInductor, l, failure);
}

} // namespace spice
