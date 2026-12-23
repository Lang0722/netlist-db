#include "elab/rcl_line.h"

#include "element/shared.h"
#include "text/chars.h"

namespace spice {

using std::string_view;

RclReading read_rcl_line(const ElementLine& line, const InstancePath& path, CardFinder& cards) {
    const Passive& written = line.passive();
    const std::size_t count = written.word.is_set() ? 1 + written.more_words.size() : 0;
    auto word = [&](std::size_t k) -> const Value& {
        return k == 0 ? written.word : written.more_words[k - 1];
    };
    auto text = [&](std::size_t k) { return line.text(word(k).text()); };
    auto is_name = [&](std::size_t k) {
        return k < count && !word(k).quoted() && is_name_word(text(k));
    };
    auto is_card = [&](std::size_t k) {
        return is_name(k) &&
               cards.line_card(path, line.kind(), text(k)).status == LineCard::Status::Found;
    };
    // (the levels of a definition as written have no parameters: WrittenPath)
    const ParamScope* scope = path.back().scope;
    auto is_undefined = [&](std::size_t k) {
        if (scope == nullptr || !is_name(k)) return false;
        const EvalResult value = scope->eval_text(text(k));
        return !value.ok && value.error.kind == EvalError::Kind::Undefined &&
               equals_ignore_case(value.error.name, text(k));
    };

    RclReading reading;
    std::size_t next = 0;
    auto take_model = [&] {
        reading.model_undefined = !is_card(next) && is_undefined(next);
        reading.model = text(next++);
    };
    // A model first. (Of two words that are not defined the second is the model.)
    if (is_card(0) || (is_undefined(0) && !is_card(1) && !is_undefined(1))) take_model();
    // The value: a word, or the parameter of the letter (`r=`). A number
    // gives way to the parameter; a name or an expression does not.
    if (next < count) {
        const Value& value = word(next++);
        reading.value = value.is_number() && written.key.is_set() ? written.key : value;
    } else {
        reading.value = written.key;
    }
    // A model after the value: an inductor reads it; R and C do not read
    // their value in this order.
    const bool inductor = line.kind() == RecordKind::Inductor;
    const bool card = is_card(next);
    if (reading.model.empty() && (card || is_undefined(next) || (inductor && is_name(next)))) {
        take_model();
        reading.model_after_value = card && !inductor;
    }
    for (; next < count && reading.tcs < 2; ++next) reading.tc[reading.tcs++] = word(next);
    if (next < count) reading.unplaced = word(next).written();
    return reading;
}

} // namespace spice
