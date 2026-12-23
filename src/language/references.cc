// The places that name what a place names.
#include "language/references.h"

#include <algorithm>
#include <functional>
#include <string>

#include "language/lookup.h"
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

// The name that a device writes for a card of a bin: `nch` for `nch.1`
string_view base_name(string_view name) {
    std::size_t dot = name.rfind('.');
    if (dot == string_view::npos || dot + 1 == name.size()) return name;
    for (char c : name.substr(dot + 1)) {
        if (c < '0' || c > '9') return name;
    }
    return name.substr(0, dot);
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

void add(std::vector<Found>& to, const LanguageDeck* deck, const std::vector<FilePlace>& places) {
    for (const FilePlace& place : places) to.push_back(Found{deck, place.file, place.span});
}

} // namespace

bool net_named(Reader& reader, std::uint32_t file, std::size_t offset, NetAt& found) {
    if (!net_at(reader, file, offset, found.net, found.word, found.name)) return false;
    Asked asked;
    asked_at(reader, file, offset, asked);
    if (asked.kind == Asked::Kind::Definition) {
        found.is_port = true;
        found.port = target_of(reader, asked.target);
    } else {
        found.is_port = port_named(reader, asked.level, found.name, found.port);
    }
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
    case Target::Kind::Model:
        return sites_naming(reader, target, *files,
                            {editor::SiteKind::Model, editor::SiteKind::ModelOrValue}, name,
                            base_name(name));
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
        if (waits_for_deck(place, wait)) {
            answer.waits = Waits{true, place.deck, ""};
            return answer;
        }
    }
    for (const Place& place : places) {
        Reader& reader = place.deck->reader();
        NetAt net;
        if (net_named(reader, place.file, place.offset, net)) {
            if (!net.is_port) {
                add(answer.uses, place.deck, places_below(reader, net.net));
                continue;
            }
            answer.declarations.push_back(Found{place.deck, net.port.file, net.port.name});
            // The net of the port in its subckt, the pins that connect it,
            // then what is below it
            std::vector<FilePlace> found = net_places(reader, net.net);
            const SubcktDef* def = reader.document().sources[net.net.cell].subckt;
            const std::vector<Span>& ports = def->def->ports;
            std::size_t pin = 0;
            while (pin < ports.size() && ports[pin].start != net.port.name.start) ++pin;
            for (const LineAt& at : lines_calling(reader, *def)) {
                const std::vector<Span>& nodes = at.line->subckt_call().nodes;
                if (pin < nodes.size()) found.push_back(FilePlace{at.file, nodes[pin]});
            }
            add(answer.uses, place.deck, found);
            add(answer.uses, place.deck, places_below(reader, net.net));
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
