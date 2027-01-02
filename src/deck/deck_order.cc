#include "deck/deck_order.h"

#include <iterator>
#include <utility>

#include "deck/include_lines.h"
#include "messages.h"

namespace spice {

namespace {

constexpr std::uint32_t kNoFile = IncludeResult::kNoFile;

// A file to visit, and the path it gets when this is its first visit
struct Visit {
    LoadedFile* file = nullptr;
    std::string path;
};

// The file with the path that the deck shows it with. Another deck has the one
// that was taken over, so this deck gets a copy when the path is not the same.
std::shared_ptr<const SourceFile> shown_as(LoadedFile& file, std::string path) {
    if (file.parsed == nullptr) {
        if (file.kept->path == path) return file.kept;
        file.parsed = std::make_shared<SourceFile>(*file.kept);
    }
    file.parsed->path = std::move(path);
    return file.parsed;
}

} // namespace

Diagnostic LoadedFile::error(const std::string& shown) const {
    return failure->no_section ? messages::no_lib_section(shown, section)
                               : messages::io(shown, failure->reason);
}

Deck put_in_deck_order(const std::vector<LoadedFile*>& top_files) {
    Deck deck;
    std::vector<const LoadedFile*> targets; // of Deck::includes; null: it cannot be read

    // In deck order; the first visit of a file gives it its place and its
    // path. The next visit last: a list, not the call stack, as a chain of
    // includes can be very long.
    std::vector<Visit> todo;
    for (auto top = top_files.rbegin(); top != top_files.rend(); ++top) {
        todo.push_back(Visit{*top, (*top)->path}); // it keeps the path that was given
    }
    std::vector<Visit> included;
    while (!todo.empty()) {
        Visit visit = std::move(todo.back());
        todo.pop_back();
        LoadedFile& file = *visit.file;
        if (file.place != kNoFile) continue; // visited already
        file.place = static_cast<std::uint32_t>(deck.files.size());
        deck.files.push_back(shown_as(file, std::move(visit.path)));
        deck.reads.push_back(file.read);

        const SourceFile& source = *deck.files.back();
        const std::string folder = folder_of(source.path);
        included.clear();
        auto next = file.includes.begin();
        for_each_include(source.root, [&](const Include& line) {
            const LoadedInclude& to = *next++;
            // The path as this line spells it
            std::string path =
                to.where.in_including_folder ? join_path(folder, to.where.name) : to.where.path;
            deck.include_index.emplace(&line, static_cast<std::uint32_t>(deck.includes.size()));
            IncludeResult& result = deck.includes.emplace_back();
            if (!to.file->failure) {
                targets.push_back(to.file);
                included.push_back(Visit{to.file, std::move(path)});
                return;
            }
            targets.push_back(nullptr);
            result.error = to.file->error(path);
            result.error.pos = line.pos;
            result.section = to.file->section;
            result.path = std::move(path);
        });
        todo.insert(todo.end(), std::make_move_iterator(included.rbegin()),
                    std::make_move_iterator(included.rend()));
    }

    for (const LoadedFile* top : top_files) deck.top_files.push_back(top->place);
    for (std::size_t k = 0; k < targets.size(); ++k) { // now each file has its place
        if (targets[k] != nullptr) deck.includes[k].file = targets[k]->place;
    }
    return deck;
}

} // namespace spice
