// The errors of the queries and the readers of their enum arguments.
#include "query/answers.h"

#include "dspf/format/source.h"
#include "text/chars.h"

namespace spice::query {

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

std::string not_found_message(const QueryError& error) {
    std::string message = "no " + error.what + " named `" + error.name + "`";
    for (const std::string& name : error.suggestions) {
        message += &name == &error.suggestions.front() ? "; did you mean " : ", ";
        message += name;
    }
    if (!error.suggestions.empty()) message += "?";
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

bool dspf_unread(QueryError& error, std::string_view path, const dspf::ReadError& why) {
    const std::string file = "the DSPF `" + std::string(path) + "`";
    if (why.changed) {
        return query_failed(error, QueryError::Kind::SourceChanged,
                            file + " changed since the load (its size or its modification "
                                   "time): its lines cannot be read again. Load the deck again");
    }
    return query_failed(error, QueryError::Kind::SourceUnreadable,
                        file + " cannot be read again (" + why.message +
                            "): its lines are not given");
}

bool read_subckt_sort(std::string_view text, SubcktSort& sort, QueryError& error) {
    const std::string name = ascii_lower(trim(text));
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
    const std::string name = ascii_lower(trim(text));
    if (name == "logical") {
        view = NetView::Logical;
    } else if (name == "physical") {
        view = NetView::Physical;
    } else {
        return bad_argument(error,
                            "view `" + std::string(text) + "` is not one of `logical`, `physical`");
    }
    return true;
}

bool read_trace_dir(std::string_view text, TraceDir& direction, QueryError& error) {
    const std::string name = ascii_lower(trim(text));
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

bool read_signal_dir(std::string_view text, SignalDir& direction, QueryError& error) {
    const std::string name = ascii_lower(trim(text));
    if (name != "back" && name != "forward") {
        return bad_argument(error, "direction `" + std::string(text) +
                                       "` is not one of `back`, `forward`");
    }
    direction = name == "back" ? SignalDir::Back : SignalDir::Forward;
    return true;
}

bool read_register_rule(std::string_view text, bool& goes_through, QueryError& error) {
    const std::string name = ascii_lower(trim(text));
    if (!name.empty() && name != "stop" && name != "through") {
        return bad_argument(error, "registers `" + std::string(text) +
                                       "` is not one of `stop`, `through`");
    }
    goes_through = name == "through";
    return true;
}

} // namespace spice::query
