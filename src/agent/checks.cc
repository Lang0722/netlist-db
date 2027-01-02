// `circuit_checks`: what looks like a mistake.
#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "agent/answers.h"
#include "agent/lines.h"
#include "agent/rows.h"

namespace spice::agent {

using std::size_t;
using std::string;

constexpr size_t kMost = 80; // in one answer

// `open_gate` as words
static string words_of(string kind) {
    std::replace(kind.begin(), kind.end(), '_', ' ');
    return kind;
}

// `1,000 one end, 12 open gate`: the most frequent first
static string kinds_of(const std::vector<Value>& checks) {
    std::vector<std::pair<string, size_t>> kinds;
    for (const Value& check : checks) {
        const string kind = text_of(check["kind"]);
        const auto known = std::find_if(kinds.begin(), kinds.end(),
                                        [&](const auto& one) { return one.first == kind; });
        if (known == kinds.end()) {
            kinds.emplace_back(kind, 1);
        } else {
            ++known->second;
        }
    }
    std::stable_sort(kinds.begin(), kinds.end(),
                     [](const auto& a, const auto& b) { return a.second > b.second; });
    Texts texts;
    for (const auto& [kind, n] : kinds) texts.push_back(whole(n) + " " + words_of(kind));
    return joined(texts);
}

bool checks(Bench& bench, const Given& given, string& text) {
    const string *name = given.text("path"), *kind = given.text("kind");
    const size_t first = given.number("first", 1);
    string path, where;
    if (name != nullptr) {
        Value level;
        if (!bench.find_level(name, path, text) ||
            !read_answer(bench.navigator().children(path, 0), level, text)) {
            return false;
        }
        const string cell = text_of(level["cell"]);
        where = " in " + level_name(path) + (cell.empty() ? "" : " (cell " + cell + ")") +
                " and all below it";
    }
    Value all;
    if (!read_answer(bench.navigator().checks(path), all, text)) return false;
    std::vector<Value> rows = all["rows"].elements();
    const size_t known = rows.size();
    const bool is_part = found_count(all) > known; // (of very many only the first ones are told)
    if (kind != nullptr && !kind->empty()) {
        const string there = kinds_of(rows), wanted = words_of(*kind);
        const auto is_other = [&](const Value& one) {
            const string level = text_of(one["level"]);
            return words_of(text_of(one["kind"])) != wanted && level != wanted &&
                   level + "s" != wanted;
        };
        rows.erase(std::remove_if(rows.begin(), rows.end(), is_other), rows.end());
        if (rows.empty()) {
            text = "No check here is of the kind " + wanted + "." +
                   (there.empty() ? "" : " There are: " + there + ".");
            return false;
        }
    }
    Texts some;
    for (const Value& check : rows) some.push_back(check_line(check, bench));
    some = with_rows(some);
    const size_t count = some.size();
    if (!starts_in(first, count, text)) return false;
    some.erase(some.begin(), some.begin() + static_cast<std::ptrdiff_t>(first - 1));
    some.resize(std::min(kMost, some.empty() ? 0 : fitting(some)));
    const bool is_cut = some.size() < count, is_folded = count < rows.size();
    Lines lines;
    if (name != nullptr) lines.add(checks_of_line(all, path, bench));
    lines.add(found_count(all) == 0 ? "The checks find nothing" + where + "."
                                    : found_text(all) + where + ":");
    if (is_part) lines.add("(Only the first " + whole(known) + " are known here.)");
    if (is_cut || is_folded) {
        lines.add("(" + kinds_of(rows) + (kind == nullptr ? "; kind picks one of these." : ".") +
                  (is_folded ? " Those that are alike are in one row." : "") +
                  (is_cut
                       ? " Here are " + string(is_folded ? "the rows " : "") + whole(first) +
                             " to " + whole(first + some.size() - 1) + " of " + whole(count) + "."
                       : "") +
                  ")");
    }
    text = lines.add(some).text();
    return true;
}

} // namespace spice::agent
