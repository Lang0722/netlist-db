// The places that name what a place names.
#include "language/references.h"

#include <algorithm>
#include <string>

#include "language/lookup.h"
#include "models/bin_rules.h"
#include "text/chars.h"

namespace spice::language {

namespace {

using std::string_view;

// Whether the word at `place` of `file` names `target`
bool names(Reader& reader, std::uint32_t file, std::size_t offset, const Target& target) {
    Asked asked;
    if (!asked_at(reader, file, offset, asked)) return false;
    std::vector<Target> found = definitions(reader, asked);
    return std::find(found.begin(), found.end(), target) != found.end();
}

// The sites of `kinds` in `files` whose text is `name` or `other`, that name
// `target`
std::vector<FilePlace> sites_naming(Reader& reader, const Target& target,
                                    const std::vector<std::uint32_t>& files,
                                    std::initializer_list<editor::SiteKind> kinds, string_view name,
                                    string_view other) {
    std::vector<FilePlace> found;
    for (std::uint32_t file : files) {
        for (const editor::Site& site : reader.document().files[file].sites) {
            auto kind = site.kind();
            if (std::find(kinds.begin(), kinds.end(), kind) == kinds.end()) continue;
            Span span = span_at(site.start, site.len);
            string_view written = reader.text(file, span);
            if (!equals_ignore_case(written, name) && !equals_ignore_case(written, other)) {
                continue;
            }
            if (names(reader, file, site.start, target)) found.push_back(FilePlace{file, span});
        }
    }
    return found;
}

// The starts of the words of `text` that are `name` in any letter case
std::vector<std::size_t> whole_words(string_view text, string_view name) {
    std::vector<std::size_t> found;
    std::string lower = ascii_lower(text);
    std::string lower_name = ascii_lower(name);
    for (std::size_t at = lower.find(lower_name); at != std::string::npos;
         at = lower.find(lower_name, at + 1)) {
        std::size_t end = at + name.size();
        if ((at == 0 || !in_plain_name(text[at - 1])) &&
            (end == text.size() || !in_plain_name(text[end]))) {
            found.push_back(at);
        }
    }
    return found;
}

// The words of `files` that are `name` in any letter case, that name `target`
std::vector<FilePlace> words_naming(Reader& reader, const Target& target,
                                    const std::vector<std::uint32_t>& files, string_view name) {
    std::vector<FilePlace> found;
    std::size_t total = 0;
    for (std::uint32_t file : files) total += reader.document().files[file].text.size();
    if (total > kMaxSearchBytes || name.empty()) return found;
    for (std::uint32_t file : files) {
        for (std::size_t at : whole_words(reader.document().files[file].text, name)) {
            bool is_definition = file == target.file && at == target.name.start;
            if (!is_definition && names(reader, file, at, target)) {
                found.push_back(FilePlace{file, span_at(at, name.size())});
            }
        }
    }
    return found;
}

// The words of the `.param` functions of the file of the argument `target`
// that name it
std::vector<FilePlace> argument_uses(Reader& reader, const Target& target, string_view name) {
    std::vector<FilePlace> found;
    const editor::File& file = reader.document().files[target.file];
    for (const editor::Site& site : file.sites) {
        if (site.kind() != editor::SiteKind::Function) continue;
        for (std::size_t at : whole_words(file.text.substr(site.start, site.len), name)) {
            at += site.start;
            if (at != target.name.start && names(reader, target.file, at, target)) {
                found.push_back(FilePlace{target.file, span_at(at, name.size())});
            }
        }
    }
    return found;
}

// Adds the nodes of the X lines that connect the port that `net` is
void add_pins(Reader& reader, const NetAt& net, std::vector<FilePlace>& found) {
    const SubcktDef& def = *reader.document().levels[net.net.cell].subckt;
    const std::vector<Span>& ports = def.def->ports;
    std::size_t pin = 0;
    while (pin < ports.size() && ports[pin].start != net.port.name.start) ++pin;
    for (const LineAt& at : lines_calling(reader, def)) {
        const std::vector<Span>& nodes = at.line->subckt_call().nodes;
        if (pin < nodes.size()) found.push_back(FilePlace{at.file, nodes[pin]});
    }
}

void add(std::vector<Found>& to, const LanguageDeck* deck, const std::vector<FilePlace>& places) {
    for (const FilePlace& place : places) to.push_back(Found{deck, place.file, place.span});
}

} // namespace

bool net_named(Reader& reader, std::uint32_t file, std::size_t offset, NetAt& found) {
    Asked asked;
    if (!asked_at(reader, file, offset, asked)) return false;
    std::uint32_t level = asked.level;
    if (asked.kind == Asked::Kind::Definition) {
        const editor::NameDef& def = reader.document().defs[asked.target];
        if (def.kind != editor::DefKind::Port) return false;
        level = def.level;
    } else if (asked.kind != Asked::Kind::Node && asked.kind != Asked::Kind::Pin) {
        return false;
    }
    if (level == editor::kNone) return false;
    found.word = asked.word;
    found.name = std::string(reader.text(file, asked.word));
    found.net = net_of(reader, level, found.name);
    found.is_port = port_named(reader, level, found.name, found.port);
    return true;
}

std::vector<FilePlace> uses_of(Reader& reader, const Target& target,
                               const std::vector<std::uint32_t>* files) {
    std::vector<std::uint32_t> all;
    if (files == nullptr) {
        for (std::uint32_t f = 0; f < reader.document().files.size(); ++f) all.push_back(f);
        files = &all;
    }
    string_view name = reader.text(target.file, target.name);
    switch (target.kind) {
    case Target::Kind::Subckt:
        return sites_naming(reader, target, *files, {editor::SiteKind::Callee}, name, name);
    case Target::Kind::Model: {
        string_view base = name; // (a device writes `nch` for the bin `nch.1`)
        bin_base(name, base);
        return sites_naming(reader, target, *files,
                            {editor::SiteKind::Model, editor::SiteKind::ModelOrValue}, name, base);
    }
    case Target::Kind::Param:
    case Target::Kind::Function: return words_naming(reader, target, *files, name);
    case Target::Kind::Argument:
        if (std::find(files->begin(), files->end(), target.file) == files->end()) break;
        return argument_uses(reader, target, name);
    case Target::Kind::Port:
    case Target::Kind::File: break;
    }
    return {};
}

References references(const std::vector<Place>& places, bool wait) {
    References answer;
    for (const Place& place : places) {
        answer.waits = waits_for_deck(place, wait);
        if (answer.waits) return answer;
    }
    for (const Place& place : places) {
        Reader& reader = place.deck->reader();
        NetAt net;
        if (net_named(reader, place.file, place.offset, net)) {
            // its nodes in its cell, the pins that connect it, then what is below it
            std::vector<FilePlace> found = net_places(reader, net.net);
            if (net.is_port) {
                answer.declarations.push_back(Found{place.deck, net.port.file, net.port.name});
                add_pins(reader, net, found);
            }
            add_places_below(reader, net.net, found);
            add(answer.uses, place.deck, found);
            continue;
        }
        Asked asked;
        if (!asked_at(reader, place.file, place.offset, asked)) continue;
        for (const Target& target : definitions(reader, asked)) {
            if (target.kind == Target::Kind::File) continue;
            answer.declarations.push_back(Found{place.deck, target.file, target.name});
            add(answer.uses, place.deck, uses_of(reader, target, nullptr));
        }
    }
    return answer;
}

} // namespace spice::language
