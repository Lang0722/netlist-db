#include "element/split_model.h"

#include "element/shared.h"
#include "scan/number.h"

namespace spice {

using std::string_view;

bool split_model(const Cursor& c, const std::vector<Span>& words, string_view element,
                 messages::Names names, std::size_t full_nodes, ModelSplit& out,
                 Failure& failure) {
    const bool is_mosfet = names.count == 0;
    const std::size_t count = words.size();
    auto text = [&](std::size_t k) { return text_at(c, words[k]); };
    auto split_at = [&](std::size_t k) {
        out.nodes.assign(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(k));
        out.model = words[k];
    };
    auto digit_first = [&](std::size_t k) {
        split_at(k);
        return failure.at_word(messages::digit_first_model(element, text(k), true),
                               words[k]);
    };

    // Whether a word is a number, read into `n`: on a MOSFET line, `2u*1` is
    // an expression
    ScannedNumber n;
    double value = 0;
    auto is_number = [&](std::size_t k) {
        return scan_number(text(k), n) && (!is_mosfet || plain_word(text(k), value));
    };
    // Whether `n` is the whole word `k`, with at most one scale factor
    auto is_exact = [&](std::size_t k) { return n.exact && n.len == text(k).size(); };

    std::size_t model = count;
    std::size_t inexact = count; // the last such word: `2umos`, `2n7002`
    for (std::size_t k = count; k-- > 0 && model == count;) {
        if (is_number(k)) {
            if (inexact == count && !is_exact(k)) inexact = k;
        } else if (!scan_number(text(k), n) && !gives_no_value(text(k))) {
            model = k;
        }
    }
    if (model == count) {
        return inexact < count ? digit_first(inexact) : failure.set(messages::no_model(element));
    }
    split_at(model);

    for (std::size_t k = model + 1; k < count; ++k) {
        if (!is_number(k)) {
            // `OFF`, a lone `+` or `2u*1`: a place of a MOSFET, nothing on the other lines
            if (is_mosfet) out.positional.push_back(Value::expr(words[k]));
            continue;
        }
        // `2n7002` here is a model name that starts with a digit
        const bool letters_ignored = model >= full_nodes && (is_mosfet || n.len == text(k).size());
        if (!is_exact(k) && !letters_ignored) return digit_first(k);
        out.positional.push_back(Value::number(n.value, words[k]));
    }
    if (!is_mosfet && out.positional.size() > names.count) {
        return failure.at_word(messages::too_many_values(element, out.positional.size(), names,
                                                         "its model name"),
                               out.positional[names.count].text());
    }
    return true;
}

} // namespace spice
