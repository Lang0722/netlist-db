// R, C and L lines:
//     R1 a b 1k                  value
//     R1 a b rmod 1k             model, then value
//     L1 a b 1n lmod             value, then model: only L reads it
//     R1 a b rmod r=1k tc1=0.1   the value as the `r=` parameter
//     R1 a b 1k 0.1 0.2          value, tc1, tc2
// Rules measured on HSPICE: golden/NOTES.md, "Elements: R, C and L".
#include <string_view>

#include "element/families.h"
#include "element/shared.h"
#include "scan/items.h"
#include "scan/number.h"
#include "scan/separators.h"
#include "scan/values.h"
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
constexpr RclForm kInductor = {"l", "an inductor", false, ""};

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

bool is_exact_number(string_view text) {
    ScannedNumber n;
    return scan_number(text, n) && n.exact && n.len == text.size();
}

Word word_kind(string_view text, const Value& word) {
    if (word.is_number()) return is_exact_number(text) ? Word::Value : Word::DigitFirst;
    if (word.quoted()) return Word::Value;
    if (!has_model_name_chars(text)) return Word::Other;
    return is_ascii_digit(text.front()) ? Word::DigitFirst : Word::Name;
}

// A word that is not a key (`r` in `r=1k`)
bool read_bare_word(Cursor& c, Value& word) {
    Cursor at = c;
    if (at.starts_with('*') || !read_value(at, word) || eq_follows(at)) return false;
    c = at;
    return true;
}

// Reports a word that fits no place, whatever the model cards are
bool check_words(const Cursor& line, const RclForm& form, const Passive& e, Failure& failure) {
    if (e.more_words.empty() && !e.key.is_set()) return true;
    auto text = [&](const Value& word) { return text_at(line, word.written()); };
    auto kind = [&](const Value& word) { return word_kind(text_at(line, word.text()), word); };
    // The word in the place of the model name (before a value or `r=`)
    auto not_model = [&](bool digit_first) {
        return failure.at_word(
            messages::not_model_name(form.element, text(e.word), form.model_first, digit_first),
            e.word.written());
    };
    const Word first = kind(e.word);
    if (first == Word::DigitFirst) return not_model(true);
    if (e.more_words.empty()) return true;

    const Value& second = e.more_words[0];
    std::size_t numbers = 1; // the index in `more_words` of the first number after the value
    if (first != Word::Name) {
        // The first word is a value
        const Word after = kind(second);
        if (after == Word::DigitFirst) {
            // For R and C the place of `tc1`, for L of the model name
            return failure.at_word(
                messages::digit_after_value(form.element, text(second), form.model_first),
                second.written());
        }
        if (after == Word::Name && form.model_first) {
            return failure.at_word(
                messages::value_then_model(form.element, text(second), form.otherwise),
                second.written());
        }
        // `rmod-1 2k`: a model name with a character that model names do not
        // have, or an expression value without quotes
        if (after != Word::Name && first == Word::Other) return not_model(false);
        if (after != Word::Name) numbers = 0;
    }
    for (std::size_t k = numbers; k < e.more_words.size(); ++k) {
        const Value& n = e.more_words[k];
        if (n.is_number() || n.quoted()) continue;
        return failure.at_word(
            messages::bad_positional(form.element, text(n), messages::kRclNames), n.written());
    }
    const std::size_t count = e.more_words.size() - numbers;
    const std::size_t most = messages::kRclNames.count;
    if (count > most) {
        return failure.at_word(
            messages::too_many_values(form.element, count, messages::kRclNames, "its value"),
            e.more_words[numbers + most].written());
    }
    return true;
}

bool read_rcl(const Cursor& line, Cursor& c, const RclForm& form, Passive& out,
              Failure& failure) {
    if (!read_two_nodes(c, out.n1, out.n2, failure)) return false;
    Value word;
    auto read_word = [&](Cursor& at) { return read_bare_word(at, word); };
    if (read_after_sep(c, read_word)) {
        out.word = word;
        if (nothing_follows(c.rest)) return true; // the usual `R1 a b 1k`
        while (read_after_sep(c, read_word)) out.more_words.push_back(word);
    }
    KeyValue kv;
    while (!nothing_follows(c.rest) &&
           read_after_sep(c, [&](Cursor& at) { return read_name_value(at, kv); })) {
        if (equals_ignore_case(text_at(line, kv.key), form.key)) {
            out.key = kv.value;
        } else {
            out.params.push_back(kv);
        }
    }
    if (out.word.is_set()) return check_words(line, form, out, failure);
    if (out.key.is_set() || !out.params.empty()) return true;
    return no_value(c, form.element, form.key, failure);
}

} // namespace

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
