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
#include "query/values.h"

namespace spice::language {

namespace {

// The parameters of the last element asked for, by its path
struct LastElement {
    std::string path;
    std::vector<query::Resolved> params;
};

// The value of the text `site` of `file` on the one path of `scoped`. False
// when another text gives the value of its name: that of a later statement, of
// the branch that is taken, of the first run.
bool value_of(const Reader& reader, std::uint32_t file, const editor::ValueSite& site,
              const Scoped& scoped, LastElement& last, double& value) {
    const std::string& path = scoped.paths.front();
    const std::string name(reader.text(file, site.owner));
    query::QueryError error;
    std::vector<query::Resolved> param;
    if (site.param) {
        param.emplace_back();
        if (!query::resolve_param(*scoped.session, path, name, param[0], error)) return false;
    } else if (std::string element = element_path(path, name); last.path != element) {
        query::ElementParams found;
        query::resolve_element(*scoped.session, element, found, error);
        last = LastElement{std::move(element), std::move(found.params)};
    }
    const SourceFile& source = *reader.deck().deck()->files[file];
    const Span written = site.value->text();
    const std::string text = query::written(source, written);
    const std::uint32_t line = reader.deck().session()->session->loc(&source, written.line).line;
    for (const query::Resolved& each : site.param ? param : last.params) {
        if (each.chain.empty()) continue;
        const query::ChainStep& from = each.chain.front();
        if (from.loc.line != line || from.text != text) continue;
        value = each.value;
        return each.has_value && std::isfinite(value);
    }
    return false;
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
        std::size_t start = 0;
        std::size_t stop = 0;
        if (!editor::byte_range(f, from, to, start, stop)) continue;
        auto site = std::lower_bound(
            f.values.begin(), f.values.end(), start,
            [](const editor::ValueSite& value, std::size_t at) { return value.end() < at; });
        for (; site != f.values.end() && site->end() < stop; ++site) {
            // (a section that several sections call is read once for each)
            if (count > 0 && answer.hints.back().file == file &&
                answer.hints.back().offset == site->end()) {
                continue;
            }
            if (count >= kMaxHints) return answer;
            auto known = scopes.find(site->level);
            if (known == scopes.end()) {
                // the place in each deck that holds it
                editor::TextPlace at = editor::place_of(f, site->owner.start);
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
                known = scopes.emplace(site->level, std::move(one)).first;
            }
            double value = 0;
            if (!known->second || !value_of(reader, file, *site, *known->second, last, value)) {
                continue;
            }
            answer.hints.push_back(
                Hint{Hint::Kind::Value, file, site->end(), "= " + engineering(value)});
            ++count;
        }
    }
    return answer;
}

} // namespace spice::language
