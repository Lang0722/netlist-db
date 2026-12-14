#include "element/split_model.h"

#include <algorithm>

#include "element/shared.h"
#include "scan/number.h"

namespace spice {

namespace {

using std::string_view;

// The model name of an M, Q or D line and what comes after it
struct ModelTail {
    bool has_model = false;
    std::size_t model_at = 0;          // the index of the model name in the words
    std::vector<TextValue> positional; // the values after the model name, last first
    // After the model name, the first word that is not one number
    // (`2n7002`), and the first and the last that are not one exact number
    // (`2umos` too). Not set when there is no such word.
    Span first_not_number = Span::none();
    Span first_inexact = Span::none();
    Span last_inexact = Span::none();
};

// One pass over `words` from the end, up to the model name.
ModelTail scan_from_end(const Cursor& line, const std::vector<Span>& words, bool is_mosfet) {
    ModelTail tail;
    for (std::size_t k = words.size(); k-- > 0;) {
        Span word = words[k];
        string_view text = text_at(line, word);
        ScannedNumber n;
        if (!scan_number(text, n)) {
            if (!gives_no_value(text)) {
                tail.has_model = true;
                tail.model_at = k;
                return tail;
            }
            // `OFF` or a lone `+`: a place of a MOSFET, and dropped on
            // the other lines
            if (is_mosfet) tail.positional.push_back(TextValue{word, Value::expr(word)});
            continue;
        }
        double number = 0;
        if (is_mosfet && !plain_word(text, number)) {
            tail.positional.push_back(TextValue{word, Value::expr(word)}); // `2u*1`
            continue;
        }
        bool one_number = n.len == text.size();
        if (!one_number) tail.first_not_number = word;
        if (!one_number || !n.exact) {
            tail.first_inexact = word;
            if (!tail.last_inexact.is_set()) tail.last_inexact = word;
        }
        tail.positional.push_back(TextValue{word, Value::number(n.value)});
    }
    return tail;
}

} // namespace

bool split_model(const Cursor& line, const std::vector<Span>& words, string_view element,
                 messages::Names names, std::size_t full_nodes, ModelSplit& out,
                 Failure& failure) {
    bool is_mosfet = names.count == 0;
    auto digit_first = [&](Span word) {
        return failure.at_word(
            messages::digit_first_model(element, text_at(line, word), true, false), word);
    };

    ModelTail tail = scan_from_end(line, words, is_mosfet);
    if (!tail.has_model) {
        // A word that is not one number is a model name that starts with
        // a digit.
        if (tail.last_inexact.is_set()) return digit_first(tail.last_inexact);
        return failure.set(messages::no_model(element));
    }

    // The words after the model name that cannot be numbers there
    Span bad = Span::none();
    if (tail.model_at < full_nodes) {
        bad = tail.first_inexact;
    } else if (!is_mosfet) {
        bad = tail.first_not_number;
    }
    if (bad.is_set()) return digit_first(bad);

    if (!is_mosfet && tail.positional.size() > names.count) {
        // (the values are last first: the first one that has no name)
        Span extra = tail.positional[tail.positional.size() - 1 - names.count].text;
        return failure.at_word(messages::too_many_values(element, tail.positional.size(), names,
                                                         "its model name"),
                               extra);
    }

    std::reverse(tail.positional.begin(), tail.positional.end());
    out.nodes.assign(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(tail.model_at));
    out.model = words[tail.model_at];
    out.positional = std::move(tail.positional);
    return true;
}

} // namespace spice
