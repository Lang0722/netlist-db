// `circuit_checks`: what looks like a mistake.
#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "agent/answers.h"
#include "agent/lines.h"
#include "agent/rows.h"
#include "text/chars.h"

namespace spice::agent {

using std::size_t;
using std::string;

constexpr size_t kMost = 80; // in one answer

// `1,000 one end, 12 open gate`: the most frequent first
static string kinds_of(const Value& checks) {
    std::vector<std::pair<std::uint64_t, string>> kinds;
    for (const auto& [kind, n] : checks["kinds"].members()) {
        kinds.emplace_back(number_of(n), check_kind(kind));
    }
    std::stable_sort(kinds.begin(), kinds.end(),
                     [](const auto& a, const auto& b) { return a.first > b.first; });
    Texts texts;
    for (const auto& [n, kind] : kinds) texts.push_back(whole(n) + " " + kind);
    return joined(texts);
}

// How many are of a kind, `open gate`, or of a level, `error` or `errors`
static std::uint64_t count_of(const Value& checks, const string& wanted) {
    for (const auto& [kind, n] : checks["kinds"].members()) {
        if (check_kind(kind) == wanted) return number_of(n);
    }
    for (const string level : {"errors", "warnings", "notes"}) {
        if (wanted == level || wanted + "s" == level) return number_of(checks[level]);
    }
    return 0;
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
    if (!read_answer(bench.navigator().checks(path, true), all, text)) return false;
    std::vector<Value> rows = all["rows"].elements();
    std::uint64_t found = found_count(all);
    string kinds = kinds_of(all);
    const bool has_kind = kind != nullptr && !kind->empty();
    if (has_kind) {
        const string wanted = check_kind(ascii_lower(trim(*kind)));
        found = count_of(all, wanted);
        if (found == 0) {
            text = "No check here is of the kind " + wanted + "." +
                   (kinds.empty() ? "" : " There are: " + kinds + ".");
            return false;
        }
        kinds = whole(found) + " " + wanted;
        const auto is_other = [&](const Value& one) {
            const string level = text_of(one["level"]);
            return check_kind(text_of(one["kind"])) != wanted && level != wanted &&
                   level + "s" != wanted;
        };
        rows.erase(std::remove_if(rows.begin(), rows.end(), is_other), rows.end());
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
    if (found > rows.size()) { // (of very many of one kind)
        lines.add("(Only the first " + whole(rows.size()) + " of " + whole(found) +
                  (has_kind ? " of this kind" : "") + " are known here.)");
    }
    if (is_cut || is_folded) {
        lines.add("(" + kinds + (has_kind ? "." : "; kind picks one of these.") +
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
