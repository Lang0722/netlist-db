#include "elab/rcl_line.h"

#include "element/shared.h"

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
        return cards.line_card(path, line.kind(), text(k)).status == LineCard::Status::Found;
    };

    RclReading reading;
    std::size_t next = 0;
    // A model first, when the word names a card.
    if (is_name(next) && is_card(next)) reading.model = text(next++);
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
    if (reading.model.empty() && is_name(next) && (inductor || is_card(next))) {
        reading.model = text(next++);
        reading.model_after_value = !inductor;
    }
    for (; next < count && reading.tcs < 2; ++next) reading.tc[reading.tcs++] = word(next);
    if (next < count) reading.unplaced = word(next).written();
    return reading;
}

} // namespace spice
