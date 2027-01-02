// What several test files share: the files of the repository, a text as a
// netlist, the definitions by name, small questions about texts and numbers,
// and JSON values.
#pragma once

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "hier/roots.h"
#include "query/json_value.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "temp_folder.h"

namespace spice::query {

// (how GoogleTest shows a value)
inline void PrintTo(const Value& value, std::ostream* out) { *out << to_json(value); }

} // namespace spice::query

namespace test_kit {

// ------------------------------------------------------------ the repository

// The path of `rel` in the repository
inline std::string repo(const std::string& rel) { return std::string(SPICE_REPO_DIR) + "/" + rel; }

// The text of the file `path`
inline std::string read_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    EXPECT_TRUE(in.good()) << path;
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// The path of the deck `name` of tests/hspice/, which the build unpacks, or of
// another `file` of it
inline std::string deck_path(const std::string& name, const std::string& file = "deck.sp") {
    return std::string(SPICE_DECKS_DIR) + "/" + name + "/" + file;
}

// The paths of the decks of tests/hspice/ and tests/decks/, sorted
inline std::vector<std::string> all_decks() {
    std::vector<std::string> paths;
    for (const std::string& root : {std::string(SPICE_DECKS_DIR), repo("tests/decks")}) {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
            if (entry.path().extension() == ".sp") paths.push_back(entry.path().string());
        }
    }
    std::sort(paths.begin(), paths.end());
    return paths;
}

// -------------------------------------------------------------- a netlist

// A netlist with the deck that it points into
struct Built {
    explicit Built(const std::string& path)
        : deck(spice::parse_deck({path})), netlist(spice::build_netlist(deck)) {}

    spice::Deck deck;
    spice::Netlist netlist;
};

inline std::unique_ptr<Built> build_file(const std::string& path) {
    return std::make_unique<Built>(path);
}

using Files = std::vector<std::pair<std::string, std::string>>; // name, text

// The netlist of `text` (a title line is added), with the files `more` beside it
inline std::unique_ptr<Built> build(const std::string& text, const Files& more = {}) {
    TempFolder folder;
    for (const auto& file : more) folder.write(file.first, file.second);
    return build_file(folder.write("deck.sp", "* test\n" + text).string());
}

// The definition `name` (`outer>cell`); a test failure when there is none
inline const spice::SubcktDef* def_named(const spice::Netlist& netlist, const std::string& name) {
    const spice::FoundDefinition found = spice::find_definition(netlist, name);
    EXPECT_EQ(found.result, spice::FoundDefinition::Result::Found) << name;
    return found.def;
}

// The qualified name of `def`; `-` for the top level (null)
inline std::string qualified(const spice::SubcktDef* def) {
    return def == nullptr ? "-" : spice::qualified_name(*def);
}

// ------------------------------------------------------ texts and numbers

inline bool contains(std::string_view text, std::string_view part) {
    return text.find(part) != std::string_view::npos;
}

inline bool starts_with(std::string_view text, std::string_view head) {
    return text.substr(0, head.size()) == head;
}

inline bool ends_with(std::string_view text, std::string_view tail) {
    return text.size() >= tail.size() && text.substr(text.size() - tail.size()) == tail;
}

// `text` with every `from` replaced by `to`
inline std::string replaced(std::string text, std::string_view from, std::string_view to) {
    for (std::size_t at = text.find(from); at != std::string::npos;
         at = text.find(from, at + to.size())) {
        text.replace(at, from.size(), to);
    }
    return text;
}

// The lines of `text`, without their line ends
inline std::vector<std::string> lines_of(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
    }
    return lines;
}

// `a` and `b` differ by at most `rel` times the larger magnitude
inline bool close_rel(double a, double b, double rel) {
    return std::abs(a - b) <= rel * std::max(std::abs(a), std::abs(b));
}

// `a` and `b` agree to 12 digits: a number the engine computes, against the
// same number written in the test
inline bool close(double a, double b) { return a == b || close_rel(a, b, 1e-12); }

// ------------------------------------------------------------------- JSON

using Json = spice::query::Value;

// The JSON value of `text`; a test failure when it is not JSON
inline Json json_of(std::string_view text) {
    Json value;
    EXPECT_TRUE(spice::query::parse_json(text, value)) << text.substr(0, 200);
    return value;
}

// The string of `value`, or "" for another value
inline std::string string_of(const Json& value) {
    const std::string* text = value.string();
    return text != nullptr ? *text : "";
}

} // namespace test_kit
