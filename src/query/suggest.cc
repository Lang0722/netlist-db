// Name filters, and the names suggested for a name that names nothing.
#include "query/suggest.h"

#include "text/chars.h"

namespace spice::query {

bool glob_matches(std::string_view pattern, std::string_view text) {
    auto same_letter = [](char a, char b) { return ascii_lower(a) == ascii_lower(b); };
    std::size_t p = 0;
    std::size_t t = 0;
    // The last `*` and where in `text` it is tried; on a mismatch it takes
    // one more character.
    bool has_star = false;
    std::size_t star = 0;
    std::size_t star_text = 0;
    while (t < text.size()) {
        if (p < pattern.size() && pattern[p] == '*') {
            has_star = true;
            star = p;
            star_text = t;
            ++p;
        } else if (p < pattern.size() && (pattern[p] == '?' || same_letter(pattern[p], text[t]))) {
            ++p;
            ++t;
        } else if (has_star) {
            p = star + 1;
            t = ++star_text;
        } else {
            return false;
        }
    }
    return pattern.find_first_not_of('*', p) == std::string_view::npos;
}

bool subckt_found(const FoundDefinition& found, std::string_view name, QueryError& error) {
    if (found.result == FoundDefinition::Result::Found) return true;
    return not_found(error, "subckt", name, found.names);
}

} // namespace spice::query
