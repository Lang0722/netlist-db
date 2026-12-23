#include "deck/deck_order.h"

#include <iterator>
#include <utility>

#include "messages.h"

namespace spice {

namespace {

constexpr std::uint32_t kNoFile = IncludeResult::kNoFile;

// A file to visit, and the path it gets when this is its first visit
struct Visit {
    std::uint32_t file = kNoFile;
    std::string path;
};

// Makes the results of the include lines of `scope` (of a file in `folder`)
// and appends the files they read to `included`, in line order. Recursion
// over `.subckt` bodies is bounded by kMaxNesting.
void take_includes(const LoadedDeck& loaded, Scope& scope, const std::string& folder,
                   std::vector<IncludeResult>& results, std::vector<Visit>& included) {
    for (Record record : scope.order) {
        if (record.kind == RecordKind::Subckt) {
            take_includes(loaded, scope.subckts[record.index].body, folder, results, included);
        } else if (record.kind == RecordKind::Include) {
            Include& include = scope.includes[record.index];
            const LoadedInclude& line = loaded.includes[include.request];
            // The path as this line spells it
            std::string path = line.where.in_including_folder
                                   ? join_path(folder, line.where.name)
                                   : line.where.path;
            IncludeResult result;
            auto failure = loaded.failed.find(line.file);
            if (failure == loaded.failed.end()) {
                result.file = line.file; // an old index until the files are in deck order
                included.push_back(Visit{line.file, std::move(path)});
            } else {
                const std::string& section = loaded.files[line.file]->section;
                result.error = failure->second.no_section
                                   ? messages::no_lib_section(path, section)
                                   : messages::io(path, failure->second.reason);
                result.error.pos = line.pos;
                result.section = section;
                result.path = std::move(path);
            }
            include.request = static_cast<std::uint32_t>(results.size());
            results.push_back(std::move(result));
        }
    }
}

} // namespace

Deck put_in_deck_order(LoadedDeck loaded) {
    Deck deck;
    // Indexes in loaded.files in deck order, and the new index of each file
    // (kNoFile while not visited)
    std::vector<std::uint32_t> order;
    std::vector<std::uint32_t> new_index(loaded.files.size(), kNoFile);

    // In deck order; the first visit of a file gives it its place and its
    // path. The next visit last: a list, not the call stack, as a chain of
    // includes can be very long.
    std::vector<Visit> todo;
    for (auto top = loaded.top_files.rbegin(); top != loaded.top_files.rend(); ++top) {
        // A top file keeps the path that was given
        todo.push_back(Visit{*top, loaded.files[*top]->path});
    }
    std::vector<Visit> included;
    while (!todo.empty()) {
        Visit visit = std::move(todo.back());
        todo.pop_back();
        if (new_index[visit.file] != kNoFile) continue; // visited already
        new_index[visit.file] = static_cast<std::uint32_t>(order.size());
        order.push_back(visit.file);

        SourceFile& file = *loaded.files[visit.file];
        file.path = std::move(visit.path);
        included.clear();
        take_includes(loaded, file.root, folder_of(file.path), deck.includes, included);
        todo.insert(todo.end(), std::make_move_iterator(included.rbegin()),
                    std::make_move_iterator(included.rend()));
    }

    deck.files.reserve(order.size());
    for (std::uint32_t old_index : order) deck.files.push_back(std::move(loaded.files[old_index]));
    for (std::uint32_t top : loaded.top_files) deck.top_files.push_back(new_index[top]);
    for (IncludeResult& result : deck.includes) {
        if (result.ok()) result.file = new_index[result.file];
    }
    return deck;
}

} // namespace spice
