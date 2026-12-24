// The port names and the values to show in some lines of a document.
#include "language/hints.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <unordered_map>

#include "language/lookup.h"
#include "language/values.h"
#include "query/resolve_element.h"
#include "query/resolve_param.h"
#include "query/values.h"
#include "text/chars.h"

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
    const std::uint32_t line = reader.deck().session()->loc(&source, written.line).line;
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

Hints pin_hints(const Place& document, editor::TextPlace from, editor::TextPlace to, bool wait) {
    Hints answer;
    answer.waits = waits_for_deck(document, wait);
    if (answer.waits) return answer;
    Reader& reader = document.deck->reader();
    for (std::uint32_t file : files_of_document(document)) {
        const editor::File& f = reader.document().files[file];
        std::size_t start = 0;
        std::size_t stop = 0;
        if (!editor::byte_range(f, from, to, start, stop)) continue;
        auto first = std::lower_bound(
            f.sites.begin(), f.sites.end(), start,
            [](const editor::Site& site, std::size_t at) { return site.start < at; });
        for (auto site = first; site != f.sites.end() && site->start < stop; ++site) {
            if (site->kind() != editor::SiteKind::Pin) continue;
            // (a section that several sections call is read once for each)
            if (!answer.hints.empty() && answer.hints.back().file == file &&
                answer.hints.back().offset == site->start) {
                continue;
            }
            if (answer.hints.size() >= kMaxHints) return answer;
            Asked asked;
            if (!asked_at(reader, file, site->start, asked)) continue;
            std::vector<Target> ports = definitions(reader, asked);
            if (ports.empty()) continue;
            std::string_view port = reader.text(ports.front().file, ports.front().name);
            if (same_name(port, reader.text(file, asked.word))) continue;
            answer.hints.push_back(
                Hint{Hint::Kind::PinName, file, site->start, std::string(port) + ":"});
        }
    }
    return answer;
}

Hints value_hints(const std::vector<Place>& documents, editor::TextPlace from,
                  editor::TextPlace to, bool wait) {
    Hints answer;
    Reader& reader = documents[0].deck->reader();
    // the one scope of each level that has one
    std::unordered_map<std::uint32_t, std::optional<Scoped>> scopes;
    LastElement last;
    for (std::uint32_t file : files_of_document(documents[0])) {
        const editor::File& f = reader.document().files[file];
        std::size_t start = 0;
        std::size_t stop = 0;
        if (!editor::byte_range(f, from, to, start, stop)) continue;
        auto site = std::lower_bound(
            f.values.begin(), f.values.end(), start,
            [](const editor::ValueSite& value, std::size_t at) { return value.end() < at; });
        for (; site != f.values.end() && site->end() < stop; ++site) {
            // (a section that several sections call is read once for each)
            if (!answer.hints.empty() && answer.hints.back().file == file &&
                answer.hints.back().offset == site->end()) {
                continue;
            }
            if (answer.hints.size() >= kMaxHints) return answer;
            auto known = scopes.find(site->level);
            if (known == scopes.end()) {
                // the place in each deck that holds it
                editor::TextPlace at = editor::place_of(f, site->owner.start);
                ScopeAnswer scope = scope_at(places_at(documents, at), false, wait);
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
        }
    }
    return answer;
}

} // namespace spice::language
