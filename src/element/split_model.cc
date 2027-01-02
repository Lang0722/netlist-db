#include "element/split_model.h"

#include "element/shared.h"
#include "scan/number.h"

namespace spice {

using std::string_view;

namespace {

struct Word {
    enum class Kind {
        Name,          // can be the model name
        Number,        // with at most one scale factor: `1.5u`
        LettersNumber, // with other letters: `2umos`, `2n7002`
        NoNumber,      // `OFF`, a lone `+`, or `2u*1` on a MOSFET line, an expression
    };
    Kind kind = Kind::Name;
    ScannedNumber number;
};

Word word_of(string_view text, bool is_mosfet) {
    Word word;
    double value = 0;
    if (!scan_number(text, word.number)) {
        if (gives_no_value(text)) word.kind = Word::Kind::NoNumber;
    } else if (is_mosfet && !word_is_number(text, value)) {
        word.kind = Word::Kind::NoNumber;
    } else {
        const bool exact = word.number.exact && word.number.len == text.size();
        word.kind = exact ? Word::Kind::Number : Word::Kind::LettersNumber;
    }
    return word;
}

} // namespace

bool split_model(const Cursor& c, const std::vector<Span>& words, string_view element,
                 bool is_mosfet, std::size_t full_nodes, ModelSplit& out, Failure& failure) {
    const std::size_t count = words.size();
    const auto split_at = [&](std::size_t k) {
        out.nodes.assign(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(k));
        out.model = words[k];
    };
    const auto digit_first = [&](std::size_t k) {
        split_at(k);
        return failure.at_word(messages::digit_first_model(element, text_at(c, words[k]), true),
                               words[k]);
    };

    std::size_t model = count;
    std::size_t with_letters = count; // the last such number
    for (std::size_t k = count; k-- > 0 && model == count;) {
        const Word::Kind kind = word_of(text_at(c, words[k]), is_mosfet).kind;
        if (kind == Word::Kind::Name) model = k;
        if (kind == Word::Kind::LettersNumber && with_letters == count) with_letters = k;
    }
    if (model == count) {
        if (with_letters == count) return failure.set(messages::no_model(element));
        return digit_first(with_letters);
    }
    split_at(model);

    for (std::size_t k = model + 1; k < count; ++k) {
        const string_view text = text_at(c, words[k]);
        const Word word = word_of(text, is_mosfet);
        if (word.kind == Word::Kind::NoNumber) {
            // (it takes a place on a MOSFET line, and none on the others)
            if (is_mosfet) out.positional.push_back(Value::expr(words[k]));
            continue;
        }
        // `2n7002` before the last node is a model name that starts with a digit
        const bool letters_ignored =
            model >= full_nodes && (is_mosfet || word.number.len == text.size());
        if (word.kind == Word::Kind::LettersNumber && !letters_ignored) return digit_first(k);
        out.positional.push_back(Value::number(word.number.value, words[k]));
    }
    return true;
}

} // namespace spice
