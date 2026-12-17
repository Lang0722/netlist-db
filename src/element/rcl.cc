// R, C and L lines:
//     R1 a b 1k                  value
//     R1 a b rmod 1k             model, then value
//     L1 a b 1n lmod             value, then model: only L reads it
//     R1 a b rmod r=1k tc1=0.1   the value as the `r=` parameter
//     R1 a b 1k 0.1 0.2          value, tc1, tc2
// Rules measured on HSPICE: golden/NOTES.md, "Elements: R, C and L".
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

struct RclForm {
    string_view key;     // `r`, `c` or `l`
    string_view element; // names the element in an error: `a resistor`
    // R and C read only "model, then value"; L reads both orders
    bool model_first;
    // What HSPICE does with "value, then model" when `model_first`
    // (`res_value_model`, `cap_value_model`)
    string_view otherwise;
};

constexpr RclForm kResistor = {"r", "a resistor", true,
                               "reads the value as a third node and rejects the line"};
constexpr RclForm kCapacitor = {
    "c", "a capacitor", true, "does not read the value in this order and uses a capacitance of 0"};
constexpr RclForm kInductor = {"l", messages::kAnInductor, false, ""};

// What a word after the nodes of an R, C or L line can be
enum class Word {
    // Letters, digits, `_`, `.` and `:`, not starting with a digit, not in
    // quotes (`rmod`, `nch.1`)
    Name,
    // A word that starts with a digit and is not an exact number (`2n7002`,
    // `5vnmos`, `2umos`, `10pF`): HSPICE rejects it as a model name
    DigitFirst,
    // An expression without quotes that is not one word (`rmod-1`, `x*2`)
    Other,
    // One number with at most one scale (`2u`, `1e-6`), or a quoted expression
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

// A word that is not a key (`r` in `r=1k`), with its text
bool read_bare_word(Cursor& c, TextValue& word) {
    Cursor at = c;
    if (!read_text_value(at, word) || eq_follows(at)) return false;
    c = at;
    return true;
}

// The items after the nodes of an R, C or L line
struct RclItems {
    // The bare words before the first `key=value`
    std::vector<TextValue> words;
    // The value of the key of the element's letter (`r=`; the last one wins)
    Value keyword;
    std::vector<KeyValue> params; // the other `key=value` parameters
};

// After the first word, if any: more words, then the `key=value` parameters.
// One loop, so that each place is tested once for the end of the statement.
void read_items(const Cursor& line, Cursor& c, const RclForm& form, RclItems& items) {
    bool words_can_follow = !items.words.empty();
    while (!nothing_follows(c.rest)) {
        TextValue word;
        if (words_can_follow &&
            read_after_sep(c, [&](Cursor& at) { return read_bare_word(at, word); })) {
            items.words.push_back(word);
            continue;
        }
        words_can_follow = false;
        KeyValue kv;
        if (!read_after_sep(c, [&](Cursor& at) { return read_name_value(at, kv); })) return;
        if (equals_ignore_case(text_at(line, kv.key), form.key)) {
            items.keyword = kv.value;
        } else {
            items.params.push_back(kv);
        }
    }
}

// Each a number or a quoted expression, at most `tc1` and `tc2`
bool check_numbers(const Cursor& line, const RclForm& form, const std::vector<TextValue>& numbers,
                   Failure& failure) {
    for (const TextValue& n : numbers) {
        if (n.value.is_number() || starts_with(text_at(line, n.text), '\'')) continue;
        return failure.at_word(
            messages::bad_positional(form.element, text_at(line, n.text), messages::kRclNames),
            n.text);
    }
    std::size_t most = messages::kRclNames.count;
    if (numbers.size() > most) {
        return failure.at_word(messages::too_many_values(form.element, numbers.size(),
                                                         messages::kRclNames, "its value"),
                               numbers[most].text);
    }
    return true;
}

// Tells which of the words are the model name, the value and the numbers
// after the value, and reports a word that fits no place. `has_keyword`: the
// line has the key of its letter (`r=`), which gives the value.
bool place_words(const Cursor& line, const RclForm& form, const std::vector<TextValue>& words,
                 bool has_keyword, Passive& out, Failure& failure) {
    auto text = [&](const TextValue& word) { return text_at(line, word.text); };
    auto kind = [&](const TextValue& word) { return word_kind(text(word), word.value); };
    // The word in the place of the model name (before a value or `r=`) is not
    // a model name
    auto not_model = [&](const TextValue& word, bool digit_first) {
        return failure.at_word(messages::not_model_name(form.element, text(word), digit_first),
                               word.text);
    };

    std::size_t numbers = words.size(); // the index of the first number after the value
    if (words.size() == 1 && !has_keyword) {
        out.value = words[0].value;
    } else if (words.size() == 1) {
        // The one word before `r=`: a name is the model; a number or an
        // expression is a value that `r=` replaces
        Word first = kind(words[0]);
        if (first == Word::DigitFirst) return not_model(words[0], true);
        if (first == Word::Name) {
            out.model = words[0].text;
        } else {
            out.value = words[0].value;
        }
    } else if (words.size() >= 2) {
        const TextValue& first = words[0];
        const TextValue& second = words[1];
        Word first_kind = kind(first);
        numbers = 2;
        if (first_kind == Word::DigitFirst) return not_model(first, true);
        if (first_kind == Word::Name) {
            out.model = first.text;
            out.value = second.value;
        } else {
            // The first word is a value
            Word second_kind = kind(second);
            if (second_kind == Word::DigitFirst) {
                // For R and C the place of `tc1`, for L of the model name
                return failure.at_word(
                    messages::digit_first_model(form.element, text(second), true, true),
                    second.text);
            }
            if (second_kind == Word::Name && form.model_first) {
                return failure.at_word(
                    messages::value_then_model(form.element, text(second), form.otherwise),
                    second.text);
            }
            if (second_kind == Word::Name) {
                out.model = second.text;
            } else if (first_kind == Word::Other) {
                // `rmod-1 2k`: a model name with a character that model names
                // do not have, or an expression value without quotes
                return not_model(first, false);
            } else {
                numbers = 1;
            }
            out.value = first.value;
        }
    }
    out.positional.assign(words.begin() + static_cast<std::ptrdiff_t>(numbers), words.end());
    return check_numbers(line, form, out.positional, failure);
}

bool read_rcl(const Cursor& line, Cursor& c, const RclForm& form, Passive& out,
              Failure& failure) {
    if (!read_two_nodes(c, out.n1, out.n2, failure)) return false;

    RclItems items;
    TextValue first;
    if (read_after_sep(c, [&](Cursor& at) { return read_bare_word(at, first); })) {
        if (nothing_follows(c.rest)) {
            // The common `R1 a b 1k`, read without a list
            out.value = first.value;
            return true;
        }
        items.words.push_back(first);
    }
    read_items(line, c, form, items);

    if (!place_words(line, form, items.words, items.keyword.is_set(), out, failure)) return false;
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
