// The arguments of a call: read from JSON, and checked against what the tool takes.
#include <algorithm>
#include <charconv>
#include <optional>
#include <utility>

#include "agent/tools.h"
#include "text/chars.h"

namespace spice::agent {

using std::string;
using std::string_view;
using Kind = Argument::Kind;

namespace {

// (a model writes the net `0` as a number, too)
bool read_text(const Value& value, string& text) {
    if (const string* written = value.string()) {
        text = *written;
        return true;
    }
    if (value.kind() != Value::Kind::Number) return false;
    text = query::to_json(value);
    return true;
}

// (some models write an argument that they do not use as an empty text)
bool is_blank(const string& text) { return trim(text).empty(); }

bool read_number(const Value& value, std::uint64_t& number) {
    std::optional<std::uint64_t> found = value.natural();
    if (const string* written = value.string()) { // (and a number as a text)
        const string_view word = trim(*written);
        const char* end = word.data() + word.size();
        std::uint64_t n = 0;
        const auto read = std::from_chars(word.data(), end, n);
        if (read.ec == std::errc() && read.ptr == end) found = n;
    }
    number = found.value_or(0);
    return number > 0;
}

bool read_yes(const Value& value, bool& is_yes) {
    const string* written = value.string();
    is_yes = value.boolean().value_or(written != nullptr && *written == "true");
    return value.boolean().has_value() ||
           (written != nullptr && is_one_of(*written, {"true", "false"}));
}

} // namespace

bool Given::read(const std::vector<Argument>& all, const Value& arguments, string& fault) {
    all_.clear();
    for (const auto& [name, value] : arguments.members()) {
        const auto argument =
            std::find_if(all.begin(), all.end(), [name = string_view(name)](const Argument& one) {
                return name == one.name;
            });
        if (argument == all.end()) {
            Texts names;
            for (const Argument& one : all) names.emplace_back(one.name);
            fault = "There is no argument " + name + " here" +
                    (names.empty() ? "." : ". There are: " + joined(names) + ".");
            return false;
        }
        if (value.is_null()) continue; // (as if it were not given)
        One one;
        one.name = argument->name;
        string text;
        switch (argument->kind) {
        case Kind::Text:
            if (!read_text(value, text)) {
                fault = name + " has to be a text.";
                return false;
            }
            if (argument->is_needed && is_blank(text)) continue;
            one.texts.push_back(std::move(text));
            break;
        case Kind::Texts:
            if (value.kind() == Value::Kind::Array) {
                for (const Value& part : value.elements()) {
                    if (!read_text(part, text)) {
                        fault = name + " has to be a list of texts.";
                        return false;
                    }
                    one.texts.push_back(text);
                }
            } else if (read_text(value, text)) { // (one of them without a list around it)
                one.texts.push_back(std::move(text));
            } else {
                fault = name + " has to be a list of texts.";
                return false;
            }
            one.texts.erase(std::remove_if(one.texts.begin(), one.texts.end(), is_blank),
                            one.texts.end());
            if (one.texts.empty()) continue;
            break;
        case Kind::Number:
            if (!read_number(value, one.number)) {
                fault = name + " has to be a whole number from 1 on.";
                return false;
            }
            break;
        case Kind::Yes:
            if (!read_yes(value, one.is_yes)) {
                fault = name + " has to be true or false.";
                return false;
            }
            break;
        }
        all_.push_back(std::move(one));
    }
    for (const Argument& argument : all) {
        if (argument.is_needed && find(argument.name) == nullptr) {
            fault = string(argument.name) + " is missing.";
            return false;
        }
    }
    return true;
}

const Given::One* Given::find(string_view name) const {
    for (const One& one : all_) {
        if (one.name == name) return &one;
    }
    return nullptr;
}

const string* Given::text(string_view name) const {
    const One* one = find(name);
    return one == nullptr ? nullptr : &one->texts.front();
}

const Texts* Given::texts(string_view name) const {
    const One* one = find(name);
    return one == nullptr ? nullptr : &one->texts;
}

std::uint64_t Given::number(string_view name, std::uint64_t otherwise) const {
    const One* one = find(name);
    return one == nullptr ? otherwise : one->number;
}

bool Given::yes(string_view name) const {
    const One* one = find(name);
    return one != nullptr && one->is_yes;
}

} // namespace spice::agent
