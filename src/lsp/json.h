// The JSON of the editor's messages: a value, a strict reader, and the value
// written back with the engine's writer (query/json.h).
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "query/json.h"

namespace spice::lsp {

class Value {
  public:
    enum class Kind { Null, Boolean, Number, String, Array, Object };

    Kind kind() const { return kind_; }
    bool is_null() const { return kind_ == Kind::Null; }

    // The member `key` of an object (the last one of that name); null when
    // there is none
    const Value& operator[](std::string_view key) const;
    // Element `k` of an array; null past its end
    const Value& operator[](std::size_t k) const;
    bool has(std::string_view key) const;

    std::optional<bool> boolean() const;
    // A number with no sign, fraction or exponent that fits
    std::optional<std::uint64_t> natural() const;
    std::optional<double> number() const;
    // Null unless a string
    const std::string* string() const;
    // The elements of an array; none for another value
    const std::vector<Value>& elements() const;
    const std::vector<std::pair<std::string, Value>>& members() const { return members_; }

    // The string, which is left empty
    std::string take_string();

    // Equal values; the members of an object in any order
    bool operator==(const Value& other) const;
    bool operator!=(const Value& other) const { return !(*this == other); }

  private:
    friend class Reader;

    Kind kind_ = Kind::Null;
    bool boolean_ = false;
    std::string text_; // a string, or a number as written
    std::vector<Value> elements_;
    std::vector<std::pair<std::string, Value>> members_;
};

// `text` as one JSON value; false when it is not JSON (also a string that is
// not UTF-8 or holds a lone surrogate)
bool parse_json(std::string_view text, Value& value);

void write(query::JsonWriter& json, const Value& value);
std::string to_json(const Value& value);

} // namespace spice::lsp
