#include "view/message_text.h"

#include <algorithm>
#include <cctype>
#include <vector>

#include "text/chars.h"

namespace spice::view {

using std::size_t;
using std::string;
using std::string_view;

namespace {

constexpr size_t kLongest = 120; // of a title

bool ends_with(string_view text, string_view with) {
    return text.size() >= with.size() && text.substr(text.size() - with.size()) == with;
}
bool is_name(string_view text) {
    return text.size() > 1 && text[0] == '`' && text.find('`', 1) == text.size() - 1;
}

// Without the line of the netlist, and without what it says of the instance paths of a netlist of
// definitions
string shortened(string text) {
    if (const size_t at = text.find(" (no instance path reaches"); at != string::npos) {
        const size_t end = text.find(')', at);
        if (end != string::npos) text.erase(at, end + 1 - at);
    }
    if (const size_t at = text.find(". Line: `"); at != string::npos) text.erase(at);
    return text;
}

string without_marks(string text) {
    text.erase(std::remove(text.begin(), text.end(), '`'), text.end());
    return text;
}

// (Not the name of a file or a net: `a.sp -> b.sp`)
string with_capital(string text) {
    const size_t end = text.find_first_not_of("abcdefghijklmnopqrstuvwxyz");
    if (!text.empty() &&
        (end == string::npos || string_view(" ,:;'-").find(text[end]) != string_view::npos)) {
        text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
    }
    return text;
}

// Where the sentence ends that starts at the byte `from`: what is in a name or in brackets ends
// nothing. `cuts`: where a title can end, the best place first
struct Sentence {
    size_t end;
    std::vector<size_t> cuts;
};
Sentence sentence_at(string_view text, size_t from) {
    Sentence one{text.size(), {}};
    size_t depth = 0, open = 0, closed = 0;
    for (size_t at = from; at < text.size() && one.end == text.size(); ++at) {
        const char c = text[at];
        if (c == '`') {
            at = std::min(text.find('`', at + 1), text.size() - 1);
        } else if (c == '(' && depth++ == 0) {
            open = at;
        } else if (c == ')' && depth > 0 && --depth == 0) {
            closed = at;
        }
        const string_view after = text.substr(at + 1);
        if (depth > 0 || !(after.empty() || after[0] == ' ')) continue;
        if (c == '.' || c == ':' || c == ';') one.end = at;
        if (c == ',' && (starts_with(after, " so ") || starts_with(after, " but ") ||
                         starts_with(after, " and "))) {
            one.cuts.insert(one.cuts.begin(), at);
        }
    }
    const bool has_bracket = open > from && closed + 1 == one.end,
               is_place = has_bracket && starts_with(text.substr(open), "(first at ");
    one.cuts.insert(one.cuts.begin(), is_place ? open - 1 : one.end);
    if (has_bracket && !is_place) one.cuts.push_back(open - 1);
    return one;
}

// How long the place is that a message starts with, if it does: ``M3 in subckt `a`: ``,
// `"models.lib": `. `who`: what it is about there
size_t length_of_place(string_view text, string& who) {
    const size_t end = sentence_at(text, 0).end;
    if (end < 2 || end >= text.size() || text[end] != ':') return 0;
    const string_view place = text.substr(0, end), top = "at the top level", cell = "in subckt ";
    if (place[0] == '"' && place.find('"', 1) == end - 1) return end + 2;
    const size_t name = place.back() == '`' ? place.rfind('`', end - 2) : 0;
    string_view before;
    if (ends_with(place, top)) {
        before = trim_end(place.substr(0, end - top.size()));
    } else if (name != 0 && ends_with(place.substr(0, name), cell)) {
        before = trim_end(place.substr(0, name - cell.size()));
    } else {
        return 0;
    }
    if (!before.empty() && !is_name(before) && !is_ascii_digit(before[0])) {
        return 0; // (`2 lines, the first `x1``, but no sentence)
    }
    if (who.empty()) who = without_marks(string(before));
    return end + 2;
}

// Does it only say what the next one is about? (`.ic v(a)`, `a voltage source line`, in front of a
// colon)
bool is_subject(string_view sentence) {
    return is_name(sentence) || ((starts_with(sentence, "a ") || starts_with(sentence, "an ")) &&
                                 ends_with(sentence, " line"));
}

} // namespace

string plain_message(const string& message) { return without_marks(shortened(message)); }

MessageText message_text(const string& message, const string& element) {
    const string text = shortened(message);
    string who = element;
    const size_t start = length_of_place(text, who);
    size_t from = start;
    Sentence said = sentence_at(text, from);
    if (said.end < text.size() && text[said.end] == ':' &&
        is_subject(string_view(text).substr(from, said.end - from))) {
        from = said.end + 2, said = sentence_at(text, from);
    }
    for (const size_t cut : said.cuts) {
        const string words = text.substr(start, cut - start),
                     title = without_marks(start != 0 && !who.empty() ? who + ": " + words
                                                                      : with_capital(words));
        if (title.size() > kLongest) continue;
        string rest = text.substr(std::min(text.size(), cut + 2));
        if (cut < said.end && text[cut] == ' ') {
            rest.erase(said.end - 1 - (cut + 2), 1); // (its bracket is open no more)
        }
        return {title, without_marks(with_capital(rest))};
    }
    // (a `.print` line can be long)
    const string alone =
        from == start ? ""
                      : without_marks(with_capital(text.substr(from, said.cuts.front() - from)));
    return {alone.size() > kLongest ? "" : alone, without_marks(text)};
}

} // namespace spice::view
