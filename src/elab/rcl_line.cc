#include "elab/rcl_line.h"

#include <vector>

#include "element/families.h"
#include "parse/value_faults.h"
#include "spice/levels.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

bool starts_with_quote(string_view text) {
    return !text.empty() && (text.front() == '\'' || text.front() == '"');
}

// A bare word that can name a model or a parameter: `rmod`, `nch.1`.
bool is_name(string_view text) {
    if (text.empty() || is_ascii_digit(text.front()) || starts_with_quote(text)) return false;
    for (char c : text) {
        char lower = ascii_lower(c);
        bool name_char = (lower >= 'a' && lower <= 'z') || is_ascii_digit(c) || c == '_' ||
                         c == '.' || c == ':' || static_cast<unsigned char>(c) >= 0x80;
        if (!name_char) return false;
    }
    return true;
}

char letter_of(RecordKind kind) {
    return kind == RecordKind::Resistor ? 'r' : kind == RecordKind::Capacitor ? 'c' : 'l';
}

} // namespace

RclReading read_rcl_line(const ElementLine& line,
                         const std::function<bool(string_view)>& is_card) {
    const Passive& written = line.passive();
    const SourceFile& file = *line.file;
    RclReading reading;

    // The usual line: a value alone (`R1 a b 1k`, `R1 a b r=1k`) and numbers
    // after it. The parser's fields tell it all, except that a lone name is
    // the model when it names a card, and a name after the value is a model.
    if (!written.model.is_set() && !written.word_and_key) {
        bool lone_name = written.value.is_expr() && written.positional.empty() &&
                         is_card(line.text(written.value.text()));
        if (lone_name) {
            reading.model = line.text(written.value.text());
        } else {
            reading.value = written.value;
        }
        std::size_t first = 0;
        if (!written.positional.empty()) {
            const string_view word = line.text(written.positional[0].text);
            const bool inductor = line.kind() == RecordKind::Inductor;
            if (is_name(word) && (inductor || is_card(word))) {
                reading.model = word;
                reading.model_after_value = !inductor;
                first = 1;
            }
        }
        for (std::size_t k = first; k < written.positional.size() && reading.tcs < 2; ++k) {
            reading.tc[reading.tcs++] = written.positional[k].value;
        }
        return reading;
    }

    // Any other line: the words after the nodes, one by one.
    std::vector<TextValue> words;
    Value keyword;
    read_rcl_words(file.text, written, letter_of(line.kind()), words, keyword);
    // The words read again keep the faults of their text, as the parser's
    // values do (a blank line inside a quoted TC1: golden `quoted_blank_line`)
    for (TextValue& word : words) {
        if (word.value.is_expr()) {
            word.value.set_fault(value_fault(line.text(word.value.text()), word.value.quoted()));
        }
    }
    auto text = [&](std::size_t k) { return line.text(words[k].text); };
    std::size_t next = 0;

    // A model first, when the word names a card.
    if (next < words.size() && is_name(text(next)) && is_card(text(next))) {
        reading.model = text(next++);
    }
    // The value: a word, or the parameter of the letter (`r=`). A plain
    // number gives way to the parameter; a name or an expression does not.
    if (next < words.size()) {
        bool plain_number = words[next].value.is_number() && !words[next].value.quoted();
        reading.value = plain_number && keyword.is_set() ? keyword : words[next].value;
        ++next;
    } else {
        reading.value = keyword;
    }
    // A model after the value: an inductor reads it; R and C do not read
    // their value in this order.
    if (reading.model.empty() && next < words.size() && is_name(text(next))) {
        if (line.kind() == RecordKind::Inductor) {
            reading.model = text(next++);
        } else if (is_card(text(next))) {
            reading.model = text(next++);
            reading.model_after_value = true;
        }
    }
    for (; next < words.size() && reading.tcs < 2; ++next) {
        reading.tc[reading.tcs++] = words[next].value;
    }
    if (next < words.size()) reading.unplaced = words[next].text;
    return reading;
}

} // namespace spice
