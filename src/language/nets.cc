// The nets of a deck: their keys, their places, and their steps through the
// X lines.
#include "language/nets.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "deck/paths.h"
#include "language/answers.h"
#include "language/lookup.h"
#include "netlist/level_nets.h"
#include "text/chars.h"

namespace spice::language {

namespace {

using std::string_view;

// Whether `name` has the `node_key` `key`
bool has_key(string_view name, const std::string& key) {
    return key == "0" ? is_ground_name(name) : same_name(name, key);
}

// The first port of `cell` on the net `key`, by its `.connect` joins
std::optional<std::size_t> port_on(Reader& reader, std::uint32_t cell, const std::string& key) {
    const ConnectJoins& joins = reader.joins(cell);
    const std::vector<string_view> ports = port_names(reader.document().levels[cell].subckt);
    for (std::size_t k = 0; k < ports.size(); ++k) {
        if (joins.net_of(ports[k]) == key) return k;
    }
    return std::nullopt;
}

} // namespace

Net net_of(Reader& reader, std::uint32_t level, string_view name) {
    std::uint32_t cell = reader.cell_of(level);
    std::string key = reader.joins(cell).net_of(name);
    const GlobalNets& globals = reader.globals(level);
    const NetKind kind = net_kind(key, false, globals);
    // (a port hides the global net of its name)
    if (is_shared(kind) && !port_on(reader, cell, key)) {
        return Net{true, editor::kNone, kind == NetKind::Ground ? "0" : globals.net_of.at(key)};
    }
    return Net{false, cell, key};
}

std::vector<FilePlace> net_places(Reader& reader, const Net& net,
                                  const std::vector<std::uint32_t>* files) {
    std::vector<FilePlace> found;
    const editor::Document& document = reader.document();
    // Whether `name` can be on `net` with no `.connect` at its own level: by
    // its key, or by a join of the top level
    auto may_name = [&](std::uint32_t level, string_view name) {
        if (has_key(name, net.key)) return true;
        if (!net.global) return false;
        for (const auto& [key, kept] : reader.globals(level).net_of) {
            if (kept == net.key && has_key(name, key)) return true;
        }
        return false;
    };
    auto read = [&](std::uint32_t file, const editor::Site& site) {
        const auto kind = site.kind();
        if (kind != editor::SiteKind::Node && kind != editor::SiteKind::Pin) return;
        const Span span = span_at(site.start, site.len);
        const string_view name = reader.text(file, span);
        if (!may_name(site.level, name) &&
            reader.joins(reader.cell_of(site.level)).joined.empty()) {
            return;
        }
        if (net_of(reader, site.level, name) == net) found.push_back(FilePlace{file, span});
    };
    auto asked = [&](std::uint32_t file) {
        return files == nullptr || std::find(files->begin(), files->end(), file) != files->end();
    };
    if (net.global) {
        for (std::uint32_t file = 0; file < document.files.size(); ++file) {
            if (!asked(file)) continue;
            for (const editor::Site& site : document.files[file].sites) read(file, site);
        }
        return found;
    }
    for (const SiteRun& run : reader.sites_of(net.cell)) {
        if (!asked(run.file)) continue;
        for (const editor::Site& site : run) read(run.file, site);
    }
    return found;
}

std::vector<Hop> down(Reader& reader, const Net& net, std::size_t& more) {
    std::vector<Hop> hops;
    more = 0;
    if (net.global) return hops;
    const editor::Document& document = reader.document();
    for (const SiteRun& run : reader.sites_of(net.cell)) {
        for (const editor::Site& site : run) {
            if (site.kind() != editor::SiteKind::Pin) continue;
            string_view node = reader.text(run.file, span_at(site.start, site.len));
            if (!(net_of(reader, site.level, node) == net)) continue;
            const ElementLine* line = document.files[run.file].elements[site.of];
            std::size_t pin = site.pin();
            for (const SubcktDef* def : callees(reader, site.level, *line)) {
                const std::vector<Span>& ports = def->def->ports;
                if (ports.size() != line->subckt_call().nodes.size() || pin >= ports.size()) {
                    continue;
                }
                if (hops.size() == kMaxHops) {
                    ++more;
                    continue;
                }
                Hop hop;
                hop.name = std::string(text_of(def->file->text, ports[pin]));
                hop.net = net_of(reader, reader.level_of(def->body), hop.name);
                hop.instance = std::string(line->name());
                hop.cell = std::string(def->name());
                hop.at = FilePlace{reader.file_of(def->file), ports[pin]};
                hops.push_back(std::move(hop));
            }
        }
    }
    return hops;
}

std::vector<Hop> up(Reader& reader, const Net& net, std::size_t& more) {
    std::vector<Hop> hops;
    more = 0;
    if (net.global) return hops;
    const SubcktDef* def = reader.document().levels[net.cell].subckt;
    if (def == nullptr) return hops;
    const std::vector<Span>& ports = def->def->ports;
    const std::optional<std::size_t> pin = port_on(reader, net.cell, net.key);
    if (!pin) return hops;
    for (const LineAt& at : lines_calling(reader, *def)) {
        const std::vector<Span>& nodes = at.line->subckt_call().nodes;
        if (nodes.size() != ports.size()) continue;
        if (hops.size() == kMaxHops) {
            ++more;
            continue;
        }
        Hop hop;
        hop.name = std::string(at.line->text(nodes[*pin]));
        hop.net = net_of(reader, at.level, hop.name);
        hop.instance = std::string(at.line->name());
        hop.cell = cell_name(reader, at.level);
        hop.at = FilePlace{at.file, nodes[*pin]};
        hops.push_back(std::move(hop));
    }
    return hops;
}

void add_places_below(Reader& reader, const Net& net, std::vector<FilePlace>& found) {
    std::vector<Net> seen = {net};
    std::vector<Net> todo = {net};
    while (!todo.empty() && found.size() < kMaxPlaces) {
        const Net next = std::move(todo.back());
        todo.pop_back();
        if (!(next == net)) {
            for (const FilePlace& place : net_places(reader, next)) found.push_back(place);
        }
        std::size_t more = 0;
        for (const Hop& hop : down(reader, next, more)) {
            if (seen.size() == kMaxNets) break;
            if (std::find(seen.begin(), seen.end(), hop.net) != seen.end()) continue;
            seen.push_back(hop.net);
            todo.push_back(hop.net);
        }
    }
    if (found.size() > kMaxPlaces) found.resize(kMaxPlaces);
}

std::string cell_name(Reader& reader, std::uint32_t level) {
    const editor::Document& document = reader.document();
    const SubcktDef* def = document.levels[reader.cell_of(level)].subckt;
    if (def != nullptr) return std::string(def->name());
    return std::string(file_name(document.files[0].path));
}

std::string where_text(Reader& reader, const Net& net) {
    if (net.global) return "global net";
    if (reader.document().levels[net.cell].subckt != nullptr) {
        return "in " + cell_name(reader, net.cell);
    }
    return "top level of " + cell_name(reader, net.cell);
}

} // namespace spice::language
