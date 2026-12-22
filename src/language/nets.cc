// The nets of a deck: their keys, their places, and their steps through the
// X lines.
#include "language/nets.h"

#include <utility>

#include "language/lookup.h"
#include "netlist/level_nets.h"
#include "text/chars.h"

namespace spice::language {

namespace {

using std::string_view;

// The file name of `path`
string_view file_name(string_view path) {
    std::size_t slash = path.find_last_of("/\\");
    return slash == string_view::npos ? path : path.substr(slash + 1);
}

// Whether `name` has the `node_key` `key`
bool has_key(string_view name, const std::string& key) {
    return key == "0" ? is_ground_name(name) : equals_ignore_case(name, key);
}

// The ports of `cell` on the net `key`, by its `.connect` joins
std::vector<std::size_t> ports_on(Reader& reader, std::uint32_t cell, const std::string& key) {
    const ConnectJoins& joins = reader.joins(cell);
    const std::vector<string_view> ports = port_names(reader.document().sources[cell].subckt);
    std::vector<std::size_t> on;
    for (std::size_t k = 0; k < ports.size(); ++k) {
        if (joins.net_of(ports[k]) == key) on.push_back(k);
    }
    return on;
}

} // namespace

Net net_of(Reader& reader, std::uint32_t level, string_view name) {
    std::uint32_t cell = reader.cell_of(level);
    std::string key = reader.joins(cell).net_of(name);
    const GlobalNets& globals = reader.globals(level);
    switch (net_kind(key, !ports_on(reader, cell, key).empty(), globals)) {
    case NetKind::Ground: return Net{true, editor::kNone, "0"};
    case NetKind::Global: return Net{true, editor::kNone, globals.net_of.at(key)};
    case NetKind::Port:
    case NetKind::Local: break;
    }
    return Net{false, cell, key};
}

bool net_at(Reader& reader, std::uint32_t file, std::size_t offset, Net& net, Span& word,
            std::string& name) {
    Asked asked;
    if (!asked_at(reader, file, offset, asked)) return false;
    std::uint32_t level = asked.level;
    word = asked.word;
    if (asked.kind == Asked::Kind::Definition) {
        const editor::NameDef& def = reader.document().defs[asked.target];
        if (def.kind != editor::DefKind::Port) return false;
        level = def.level;
    } else if (asked.kind != Asked::Kind::Node && asked.kind != Asked::Kind::Pin) {
        return false;
    }
    if (level == editor::kNone) return false;
    name = std::string(reader.text(file, word));
    net = net_of(reader, level, name);
    return true;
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
    auto read = [&](std::uint32_t file) {
        for (const editor::Site& site : document.files[file].sites) {
            auto kind = site.kind();
            if (kind != editor::SiteKind::Node && kind != editor::SiteKind::Pin) continue;
            std::uint32_t cell = reader.cell_of(site.level);
            if (!net.global && cell != net.cell) continue;
            Span span = span_at(site.start, site.len);
            string_view name = reader.text(file, span);
            if (!may_name(site.level, name) && reader.joins(cell).joined.empty()) continue;
            if (net_of(reader, site.level, name) == net) found.push_back(FilePlace{file, span});
        }
    };
    if (files != nullptr) {
        for (std::uint32_t file : *files) read(file);
    } else {
        for (std::uint32_t file = 0; file < document.files.size(); ++file) read(file);
    }
    return found;
}

std::vector<Hop> down(Reader& reader, const Net& net, std::size_t& more) {
    std::vector<Hop> hops;
    more = 0;
    if (net.global) return hops;
    const editor::Document& document = reader.document();
    for (std::uint32_t file = 0; file < document.files.size(); ++file) {
        for (const editor::Site& site : document.files[file].sites) {
            if (site.kind() != editor::SiteKind::Pin) continue;
            if (reader.cell_of(site.level) != net.cell) continue;
            string_view node = reader.text(file, span_at(site.start, site.len));
            if (!(net_of(reader, site.level, node) == net)) continue;
            const editor::SiteLine& statement = document.files[file].statements[site.of];
            const ElementLine* line = reader.element_at(site.level, file, statement.element_start);
            if (line == nullptr || line->kind() != RecordKind::SubcktCall) continue;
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
    const SubcktDef* def = reader.document().sources[net.cell].subckt;
    if (def == nullptr) return hops;
    const std::vector<Span>& ports = def->def->ports;
    const std::vector<std::size_t> on = ports_on(reader, net.cell, net.key);
    if (on.empty()) return hops;
    const std::size_t pin = on.front();
    for (const LineAt& at : lines_calling(reader, *def)) {
        const std::vector<Span>& nodes = at.line->subckt_call().nodes;
        if (nodes.size() != ports.size()) continue;
        if (hops.size() == kMaxHops) {
            ++more;
            continue;
        }
        Hop hop;
        hop.name = std::string(at.line->text(nodes[pin]));
        hop.net = net_of(reader, at.level, hop.name);
        hop.instance = std::string(at.line->name());
        hop.cell = cell_name(reader, at.level);
        hop.at = FilePlace{at.file, nodes[pin]};
        hops.push_back(std::move(hop));
    }
    return hops;
}

std::vector<FilePlace> places_below(Reader& reader, const Net& net) {
    std::vector<Net> seen = {net};
    std::vector<Net> todo = {net};
    std::vector<FilePlace> found;
    while (!todo.empty()) {
        Net next = std::move(todo.back());
        todo.pop_back();
        for (const FilePlace& place : net_places(reader, next)) found.push_back(place);
        if (found.size() >= kMaxPlaces) {
            found.resize(kMaxPlaces);
            break;
        }
        std::size_t more = 0;
        for (Hop& hop : down(reader, next, more)) {
            bool known = false;
            for (const Net& old : seen) known = known || old == hop.net;
            if (!known && seen.size() < kMaxNets) {
                seen.push_back(hop.net);
                todo.push_back(std::move(hop.net));
            }
        }
    }
    return found;
}

std::string cell_name(Reader& reader, std::uint32_t level) {
    const editor::Document& document = reader.document();
    const SubcktDef* def = document.sources[reader.cell_of(level)].subckt;
    if (def != nullptr) return std::string(def->name());
    return std::string(file_name(document.files[0].path));
}

std::string where_text(Reader& reader, const Net& net) {
    if (net.global) return "global net";
    if (reader.document().sources[net.cell].subckt != nullptr) {
        return "in " + cell_name(reader, net.cell);
    }
    return "top level of " + cell_name(reader, net.cell);
}

} // namespace spice::language
