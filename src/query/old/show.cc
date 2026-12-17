// The text forms of places, names and lists in answers.
#include "query/old/show.h"

#include <algorithm>

#include "query/old/text.h"
#include "text/number_text.h"

namespace spice::query::old {

std::string file_line(std::string_view path, std::uint32_t line) {
    std::string text(path);
    text += ':';
    text += std::to_string(line);
    return text;
}

Loc loc_of(const Database& db, LocIdx loc) {
    const LocIdx in_file = db.file_loc(loc);
    return Loc{db.files[in_file.file].path, in_file.line};
}

std::string loc_text(const Database& db, LocIdx loc) {
    const LocIdx in_file = db.file_loc(loc);
    return file_line(db.files[in_file.file].path, in_file.line);
}

std::string span_text(const Database& db, TextRef text) {
    const std::string_view file = db.file_text(text.file);
    const bool quoted = text.start > 0 && file[text.start - 1] == '\'';
    return one_line(db.text(text), quoted);
}

std::string param_shown(const Database& db, const ParamDef& p) {
    if (p.has_text) return span_text(db, p.text);
    return p.has_num ? plain_text(p.num) : std::string();
}

NameText name_text(const Database& db, const ParamDef& p) {
    return NameText{std::string(db.name(p.name)), param_shown(db, p)};
}

std::string ticked(std::string_view text) { return "`" + std::string(text) + "`"; }

std::string instance_at(std::string_view path) {
    return path.empty() ? "the top level" : ticked(path);
}

const char* plural(std::size_t count, const char* one, const char* many) {
    return count == 1 ? one : many;
}

std::string join(const std::vector<std::string>& items, std::string_view separator) {
    std::string text;
    for (const std::string& item : items) {
        if (&item != &items.front()) text += separator;
        text += item;
    }
    return text;
}

std::string capped_list(const std::vector<std::string>& items, std::size_t max) {
    std::vector<std::string> listed = items;
    if (items.size() > max) {
        listed.resize(max);
        listed.push_back("and " + std::to_string(items.size() - max) + " more");
    }
    return join(listed, ", ");
}

std::string def_name(const Database& db, DefId id) {
    if (id == kRoot) return kRootName;
    std::vector<std::string> names; // the innermost first
    for (DefId at = id; at != kNoDef; at = db.def(at).parent) {
        names.emplace_back(db.name(db.def(at).name));
    }
    std::reverse(names.begin(), names.end());
    return join(names, ">");
}

std::string role_name(const Database& db, const PinRole& role, const Def* ports) {
    switch (role.kind) {
    case PinRole::Kind::Fixed: return role.fixed;
    case PinRole::Kind::Extra: return "e" + std::to_string(role.number);
    case PinRole::Kind::Node: return "n" + std::to_string(role.number);
    case PinRole::Kind::Port: break;
    }
    if (ports != nullptr && role.number < ports->ports.size()) {
        return std::string(db.name(ports->ports[role.number]));
    }
    return "n" + std::to_string(role.number + 1);
}

std::string def_place(const Database& db, DefId def) {
    if (def == kRoot) return "at the top level";
    return "in subckt `" + def_name(db, def) + "`";
}

} // namespace spice::query::old
