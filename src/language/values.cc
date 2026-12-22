// The scopes of a place across the decks that hold it, the multiplier of an
// instance path, and the number format of the values.
#include "language/values.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "language/scopes.h"
#include "query/paths.h"
#include "query/resolve_element.h"
#include "text/chars.h"
#include "text/number_text.h"

namespace spice::language {

namespace {

struct Scale {
    double size;
    const char* letter;
};

constexpr Scale kScales[] = {
    {1e12, "t"}, {1e9, "g"},   {1e6, "meg"}, {1e3, "k"},   {1.0, ""},    {1e-3, "m"},
    {1e-6, "u"}, {1e-9, "n"},  {1e-12, "p"}, {1e-15, "f"}, {1e-18, "a"},
};

// Whether the facts of the deck of `place` are there; else `failed` says why
// not, or `waits` that the answer waits for them
bool evaluated(const Place& place, bool wait, std::string& failed, bool& waits) {
    if (place.deck->session() == nullptr) {
        failed = "the document cannot be read";
        return false;
    }
    if (place.deck->facts() != nullptr) return true;
    if (wait) {
        waits = true;
    } else {
        failed = std::string(kStillComputing);
    }
    return false;
}

// The `m` of the X line `instance` as the query session gives it; false when
// it has none
bool multiplier_of(const query::Session& session, const std::string& instance, double& m) {
    query::ElementParams line;
    query::QueryError error;
    if (!query::resolve_element(session, instance, line, error)) return false;
    for (const query::Resolved& param : line.params) {
        if (!equals_ignore_case(param.name, "m")) continue;
        m = param.value;
        return param.has_value && std::isfinite(m);
    }
    return false;
}

} // namespace

std::string engineering(double value) {
    if (value == 0 || !std::isfinite(value)) return plain_text(value);
    double size = std::fabs(value);
    const Scale* scale = nullptr;
    for (const Scale& each : kScales) {
        if (size >= each.size * 0.9999995) {
            scale = &each;
            break;
        }
    }
    if (scale == nullptr) return exp_text(value);
    double mantissa = value / scale->size;
    if (std::fabs(mantissa) >= 1000) return exp_text(value);
    // six digits in all
    int whole = static_cast<int>(std::fmax(std::floor(std::log10(std::fabs(mantissa))), 0)) + 1;
    char buffer[40];
    int len = std::snprintf(buffer, sizeof buffer, "%.*f", std::max(6 - whole, 0), mantissa);
    std::string text(buffer, static_cast<std::size_t>(len));
    if (text.find('.') != std::string::npos) {
        text.erase(text.find_last_not_of('0') + 1);
        if (text.back() == '.') text.pop_back();
    }
    return text + scale->letter;
}

std::string shown(double value) {
    std::string short_form = engineering(value);
    double size = std::fabs(value);
    std::string plain =
        size != 0 && !(size >= 1e-3 && size < 1e6) ? exp_text(value) : plain_text(value);
    return short_form == plain ? short_form : short_form + " (" + plain + ")";
}

ScopeAnswer scope_at(const std::vector<Place>& places, bool as_top_cell, bool wait) {
    ScopeAnswer answer;
    std::string failed;
    bool unused = false; // a deck reads the place in a subckt that it does not instantiate
    std::size_t last = 0;
    std::string subckt;
    for (std::size_t n = 1; n <= places.size(); ++n) {
        std::size_t k = n % places.size(); // the own deck last
        const Place& place = places[k];
        if (place.deck == nullptr) continue;
        bool waits = false;
        if (!evaluated(place, wait, failed, waits)) {
            if (!waits) continue;
            answer.result = ScopeAnswer::Result::Waits;
            answer.waits = Waits{true, k, ""};
            return answer;
        }
        Scopes scopes = scopes_at(place, wait);
        if (!scopes.found) continue;
        if (scopes.how == How::Written) {
            unused = true;
            last = k;
            subckt = scopes.subckt;
            continue;
        }
        answer.result = ScopeAnswer::Result::Found;
        answer.scoped.deck = k;
        answer.scoped.how = scopes.how;
        answer.scoped.more = scopes.more;
        answer.scoped.paths = std::move(scopes.paths);
        answer.scoped.session = place.deck->session()->session.get();
        return answer;
    }
    if (unused && !as_top_cell) {
        answer.result = ScopeAnswer::Result::NoInstance;
        return answer;
    }
    if (!unused) {
        answer.why = failed.empty() ? "the place is in no level of the deck" : failed;
        return answer;
    }
    std::shared_ptr<const Rooted> rooted = places[last].deck->as_top(subckt);
    if (rooted == nullptr) {
        if (wait) {
            answer.result = ScopeAnswer::Result::Waits;
            answer.waits = Waits{true, last, subckt};
        } else {
            answer.why = std::string(kStillComputing);
        }
        return answer;
    }
    if (rooted->deck == nullptr) {
        answer.why = rooted->error;
        return answer;
    }
    answer.result = ScopeAnswer::Result::Found;
    answer.scoped.deck = last;
    answer.scoped.how = How::Written;
    answer.scoped.paths = {""};
    answer.scoped.subckt = subckt;
    answer.scoped.session = rooted->deck->session.get();
    answer.scoped.rooted = std::move(rooted);
    return answer;
}

std::string element_path(std::string_view path, std::string_view element) {
    std::string name = ascii_lower(element);
    return path.empty() ? name : std::string(path) + "." + name;
}

bool path_multiplier(const query::Session& session, std::string_view path, Multiplier& found) {
    found = Multiplier();
    FoundPath read;
    query::QueryError error;
    // (the name of an instance can hold a `.`: golden `hier_dotted_names`)
    session.with_readers([&](query::Readers& readers) {
        return query::find_path(session, readers, path, PathWant::Instance, read, error);
    });
    for (std::size_t k = read.root_levels; k < read.steps.size(); ++k) {
        const std::string instance = read.path.substr(0, read.steps[k].name_length);
        double m = 0;
        if (!multiplier_of(session, instance, m)) continue;
        found.product *= m;
        found.from.push_back(instance + " m=" + engineering(m));
    }
    return found.product != 1;
}

} // namespace spice::language
