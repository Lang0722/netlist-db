// The port names and the values to show in some lines of a document.
#include "language/hints.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <unordered_map>

#include "language/pin_names.h"
#include "language/values.h"
#include "query/resolve_element.h"
#include "query/resolve_param.h"

namespace spice::language {

namespace {

// The values of the last element asked for, by its path
struct LastElement {
    std::string path;
    bool found = false;
    query::ElementParams params;
};

// The value of `site` of `file` on the one path of `scoped`
bool value_of(const Reader& reader, std::uint32_t file, const editor::ValueSite& site,
              const Scoped& scoped, LastElement& last, double& value) {
    const std::string& path = scoped.paths.front();
    std::string_view name = reader.text(file, span_at(site.owner_start, site.owner_len));
    query::QueryError error;
    if (site.owner_kind == editor::ValueOwner::Param) {
        query::Resolved resolved;
        if (!query::resolve_param(*scoped.session, path, name, resolved, error)) return false;
        value = resolved.value;
        return resolved.has_value && std::isfinite(value);
    }
    std::string element = element_path(path, name);
    if (last.path != element) {
        last.path = element;
        last.params = query::ElementParams();
        last.found = query::resolve_element(*scoped.session, element, last.params, error);
    }
    if (!last.found) return false;
    // (the answers name the value of an R, C or L line by its letter)
    std::string_view key = site.owner_kind == editor::ValueOwner::Element
                               ? name.substr(0, 1)
                               : reader.text(file, span_at(site.key_start, site.key_len));
    return param_value(last.params, key, value);
}

} // namespace

Hints hints(const std::vector<Place>& places, editor::TextPlace from, editor::TextPlace to,
            bool values, bool pins, bool wait) {
    Hints answer;
    if (pins) {
        PinNames names = pin_names(places[0], from, to, wait);
        if (names.waits.waits) {
            answer.waits = names.waits;
            return answer;
        }
        for (PinName& name : names.names) {
            answer.hints.push_back(
                Hint{Hint::Kind::PinName, name.file, name.offset, std::move(name.label)});
        }
    }
    if (!values) return answer;
    Reader& reader = places[0].deck->reader();
    // the one scope of each level that has one
    std::unordered_map<std::uint32_t, std::optional<Scoped>> scopes;
    LastElement last;
    std::size_t count = 0;
    for (std::uint32_t file : files_of_document(places[0])) {
        const editor::File& f = reader.document().files[file];
        if (to.line < f.base_line || from.line >= editor::end_line(f)) continue;
        std::size_t start = editor::offset_of(f, from).value_or(0);
        std::size_t stop = std::max(start, editor::offset_of(f, to).value_or(f.text.size()));
        auto site = std::lower_bound(
            f.values.begin(), f.values.end(), start,
            [](const editor::ValueSite& value, std::size_t at) { return value.end < at; });
        for (; site != f.values.end() && site->end < stop; ++site) {
            if (count >= kMaxHints) return answer;
            std::uint32_t level = reader.level_at(file, site->owner_start);
            if (level == editor::kNone) continue;
            auto known = scopes.find(level);
            if (known == scopes.end()) {
                // the place in each deck that holds it
                editor::TextPlace at = editor::place_of(f, site->owner_start);
                std::vector<Place> located(places.size());
                for (std::size_t k = 0; k < places.size(); ++k) {
                    if (!locate(places[k], at, located[k])) located[k] = Place();
                }
                ScopeAnswer scope = scope_at(located, false, wait);
                if (scope.result == ScopeAnswer::Result::Waits) {
                    answer.waits = scope.waits;
                    return answer;
                }
                std::optional<Scoped> one;
                if (scope.result == ScopeAnswer::Result::Found && scope.scoped.paths.size() == 1) {
                    one = std::move(scope.scoped);
                }
                known = scopes.emplace(level, std::move(one)).first;
            }
            double value = 0;
            if (!known->second || !value_of(reader, file, *site, *known->second, last, value)) {
                continue;
            }
            answer.hints.push_back(Hint{Hint::Kind::Value, file, site->end, "= " + engineering(value)});
            ++count;
        }
    }
    return answer;
}

} // namespace spice::language
