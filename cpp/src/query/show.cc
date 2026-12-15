#include "query/show.h"

#include <algorithm>

namespace spice::query {

std::string file_line(std::string_view path, std::uint32_t line) {
    std::string text(path);
    text += ':';
    text += std::to_string(line);
    return text;
}

Loc loc_of(const Database& db, LocIdx loc) { return Loc{db.files[loc.file].path, loc.line}; }

std::string loc_text(const Database& db, LocIdx loc) {
    return file_line(db.files[loc.file].path, loc.line);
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

std::string def_name(const Database& db, DefId id) {
    if (id == kRoot) return kRootName;
    std::vector<std::string> names; // the innermost first
    for (DefId at = id; at != kNoDef; at = db.def(at).parent) {
        names.emplace_back(db.name(db.def(at).name));
    }
    std::reverse(names.begin(), names.end());
    return join(names, ">");
}

std::string def_place(const Database& db, DefId def) {
    if (def == kRoot) return "at the top level";
    return "in subckt `" + def_name(db, def) + "`";
}

} // namespace spice::query
