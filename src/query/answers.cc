#include "query/answers.h"

#include "query/show.h"
#include "text/chars.h"

namespace spice::query {

namespace {

// The offset that `cursor` writes: decimal digits, with white space
// around them and a `+` before them allowed.
bool read_offset(std::string_view cursor, std::size_t& offset) {
    std::string_view digits = trim_end(trim_start(cursor));
    if (!digits.empty() && digits.front() == '+') digits.remove_prefix(1);
    if (digits.empty()) return false;
    offset = 0;
    for (char c : digits) {
        if (c < '0' || c > '9') return false;
        std::size_t digit = static_cast<std::size_t>(c - '0');
        if (offset > (SIZE_MAX - digit) / 10) return false;
        offset = offset * 10 + digit;
    }
    return true;
}

} // namespace

const char* kind_name(QueryError::Kind kind) {
    switch (kind) {
    case QueryError::Kind::NotFound: return "not_found";
    case QueryError::Kind::BadArgument: return "bad_argument";
    case QueryError::Kind::SourceChanged: return "source_changed";
    case QueryError::Kind::SourceUnreadable: return "source_unreadable";
    case QueryError::Kind::OverLimit: return "over_limit";
    }
    return "";
}

namespace {

// The message of the "not found" error `error`
std::string not_found_message(const QueryError& error) {
    std::string message = "no " + error.what + " named `" + error.name + "`";
    if (!error.suggestions.empty()) {
        message += "; did you mean " + join(error.suggestions, ", ") + "?";
    }
    return message;
}

} // namespace

bool not_found(QueryError& error, std::string_view what, std::string_view name,
               std::vector<std::string> suggestions) {
    error.kind = QueryError::Kind::NotFound;
    error.what = std::string(what);
    error.name = std::string(name);
    error.suggestions = std::move(suggestions);
    error.message = not_found_message(error);
    return false;
}

void suggest_instead(QueryError& error, std::vector<std::string> suggestions) {
    error.suggestions = std::move(suggestions);
    error.message = not_found_message(error);
}

bool bad_argument(QueryError& error, std::string message) {
    return query_failed(error, QueryError::Kind::BadArgument, std::move(message));
}

bool query_failed(QueryError& error, QueryError::Kind kind, std::string message) {
    error.kind = kind;
    error.message = std::move(message);
    error.what.clear();
    error.name.clear();
    error.suggestions.clear();
    return false;
}

bool read_subckt_sort(std::string_view text, SubcktSort& sort, QueryError& error) {
    const std::string name = ascii_lower(trim_end(trim_start(text)));
    if (name == "name") {
        sort = SubcktSort::Name;
    } else if (name == "copies") {
        sort = SubcktSort::Copies;
    } else if (name == "devices") {
        sort = SubcktSort::Devices;
    } else {
        return bad_argument(error, "sort `" + std::string(text) +
                                       "` is not one of `name`, `copies`, `devices`");
    }
    return true;
}

bool read_net_view(std::string_view text, NetView& view, QueryError& error) {
    const std::string name = ascii_lower(trim_end(trim_start(text)));
    if (name == "logical") {
        view = NetView::Logical;
    } else if (name == "physical") {
        view = NetView::Physical;
    } else {
        return bad_argument(error, "view `" + std::string(text) +
                                       "` is not one of `logical`, `physical`");
    }
    return true;
}

bool read_trace_dir(std::string_view text, TraceDir& direction, QueryError& error) {
    const std::string name = ascii_lower(trim_end(trim_start(text)));
    if (name == "down") {
        direction = TraceDir::Down;
    } else if (name == "up") {
        direction = TraceDir::Up;
    } else if (name == "both") {
        direction = TraceDir::Both;
    } else {
        return bad_argument(error, "direction `" + std::string(text) +
                                       "` is not one of `down`, `up`, `both`");
    }
    return true;
}

bool page_range(std::size_t total, const Page& page, PageRange& range, QueryError& error) {
    std::size_t offset = 0;
    if (page.has_cursor && !read_offset(page.cursor, offset)) {
        return bad_argument(error, "cursor `" + page.cursor +
                                       "` is not a decimal offset: pass the `next_cursor` of "
                                       "the previous page");
    }
    std::size_t left = offset < total ? total - offset : 0;
    range.first = offset;
    range.last = offset + (left < page.limit ? left : page.limit);
    range.total = total;
    return true;
}

} // namespace spice::query
