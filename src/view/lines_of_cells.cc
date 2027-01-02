// see lines_of_cells.h
#include "view/lines_of_cells.h"

#include <algorithm>

namespace spice::view {

using namespace query;

LinesOfCells::LinesOfCells(const Session& session) : session_(session) {
    for (const auto& file : session.deck().files) {
        files_[file->path].push_back(file.get());
        find_includes(*file, file->root, nullptr);
    }
}

void LinesOfCells::find_includes(const SourceFile& file, const Scope& scope, const Subckt* cell) {
    const Deck& deck = session_.deck();
    for (const Include& line : scope.includes) {
        if (const IncludeResult& read = deck.includes[line.request]; read.ok()) {
            includers_[deck.files[read.file].get()].push_back({&file, cell});
        }
    }
    for (const Subckt& inner : scope.subckts) find_includes(file, inner.body, &inner);
}

LinesOfCells::Cells LinesOfCells::around(const Loc& line) {
    Cells cells;
    std::unordered_set<const SourceFile*> seen;
    const auto files = files_.find(line.file);
    if (files == files_.end() || line.line == 0) return cells;
    for (const SourceFile* file : files->second) {
        if (!file->section.empty() && (line.line < file->first_line ||
                                       line.line > file->first_line + lines_in(file, file->text))) {
            continue; // (it is in another section)
        }
        if (const Subckt* cell = innermost(*file, file->root, line.line)) {
            cells.push_back(cell);
        } else {
            add_includers(*file, cells, seen);
        }
    }
    return cells;
}

// (the cells of a scope are in the order of the text)
const Subckt* LinesOfCells::innermost(const SourceFile& file, const Scope& scope,
                                      std::uint32_t line) {
    const auto next = std::upper_bound(scope.subckts.begin(), scope.subckts.end(), line,
                                       [&](std::uint32_t at, const Subckt& cell) {
                                           return at < session_.loc(&file, cell.text.line).line;
                                       });
    if (next == scope.subckts.begin()) return nullptr;
    const Subckt& cell = *std::prev(next);
    if (last_line(file, cell) < line) return nullptr;
    const Subckt* inner = innermost(file, cell.body, line);
    return inner != nullptr ? inner : &cell;
}

std::uint32_t LinesOfCells::last_line(const SourceFile& file, const Subckt& cell) {
    return session_.loc(&file, cell.text.line + lines_in(&cell, text_of(file.text, cell.text)))
        .line;
}
std::uint32_t LinesOfCells::lines_in(const void* of, std::string_view text) {
    const auto [place, is_new] = counts_.try_emplace(of, 0);
    if (is_new && !text.empty()) {
        place->second = static_cast<std::uint32_t>(std::count(text.begin(), text.end() - 1, '\n'));
    }
    return place->second;
}

void LinesOfCells::add_includers(const SourceFile& file, Cells& cells,
                                 std::unordered_set<const SourceFile*>& seen) const {
    const auto places = includers_.find(&file);
    if (places == includers_.end() || !seen.insert(&file).second) return;
    for (const Place& place : places->second) {
        if (place.cell != nullptr) {
            cells.push_back(place.cell);
        } else {
            add_includers(*place.file, cells, seen);
        }
    }
}

} // namespace spice::view
