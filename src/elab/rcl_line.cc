#include "elab/rcl_line.h"

#include "elab/card_finder.h"
#include "element/shared.h"
#include "text/chars.h"

namespace spice {

using std::string_view;

const RclPlaces& rcl_places(RecordKind kind) {
    static constexpr RclPlaces kResistor = {4, {"tc1", "tc2", "scale", "m"}};
    static constexpr RclPlaces kCapacitor = {5, {"tc1", "tc2", "scale", "ic", "m"}};
    static constexpr RclPlaces kInductor = {4, {"tc1", "tc2", "scale", "ic"}};
    return kind == RecordKind::Resistor    ? kResistor
           : kind == RecordKind::Capacitor ? kCapacitor
                                           : kInductor;
}

RclReading read_rcl_line(const ElementLine& line, const InstancePath& path) {
    const Passive& written = line.passive();
    const std::size_t count = written.word.is_set() ? 1 + written.more_words.size() : 0;
    auto word = [&](std::size_t k) -> const Value& {
        return k == 0 ? written.word : written.more_words[k - 1];
    };
    auto text = [&](std::size_t k) { return line.text(word(k).text()); };
    auto is_card = [&](std::size_t k) {
        return k < count && !word(k).quoted() && !word(k).is_number() &&
               line_card(path, line, text(k)).status == LineCard::Status::Found;
    };
    // (the levels of a definition as written have no parameters: WrittenPath)
    const ParamScope* scope = path.back().scope;
    auto is_undefined = [&](std::size_t k) {
        if (scope == nullptr || k >= count || word(k).quoted() || word(k).is_number() ||
            !is_name_word(text(k))) {
            return false;
        }
        const EvalResult value = scope->eval_text(text(k));
        return !value.ok && value.error.kind == EvalError::Kind::Undefined &&
               equals_ignore_case(value.error.name, text(k));
    };

    RclReading reading;
    // (the reader puts the coefficients of a `poly` first, and there is no word)
    if (count == 0 && !written.params.empty() &&
        equals_ignore_case(line.text(written.params.front().key), "poly")) {
        reading.value = written.params.front().value;
        return reading;
    }
    // A model first. (Of two words that are not defined the second is the model.)
    const bool model_first =
        is_card(0) || (is_undefined(0) && !is_card(1) && !is_undefined(1));
    std::size_t next = model_first ? 1 : 0;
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
    const bool model_after = !model_first && (is_card(next) || is_undefined(next));
    if (model_first || model_after) {
        const std::size_t at = model_first ? 0 : next++;
        reading.model = text(at);
        reading.model_undefined = !is_card(at);
        reading.model_after_value =
            model_after && !reading.model_undefined && line.kind() != RecordKind::Inductor;
    }
    reading.first_number = next == 0 ? 0 : next - 1;
    return reading;
}

} // namespace spice
