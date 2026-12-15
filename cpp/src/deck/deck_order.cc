#include "deck/deck_order.h"

#include <iterator>
#include <utility>

#include "messages.h"

namespace spice {

namespace {

constexpr std::uint32_t kNoFile = IncludeResult::kNoFile;

// A file to visit, and the path that it gets when this is its first visit
struct Visit {
    std::uint32_t file = kNoFile;
    std::string path;
};

class DeckOrder {
  public:
    explicit DeckOrder(LoadedDeck loaded) : loaded_(std::move(loaded)) {}

    Deck make_deck();

  private:
    void visit_files();
    void take_includes(Scope& scope, const std::string& folder, std::vector<Visit>& included);
    Diagnostic error_of(const ReadFailure& failure, const LoadedInclude& line,
                        const std::string& path) const;
    void use_new_indexes();

    LoadedDeck loaded_;
    Deck deck_;
    // The files in their new order (their indexes in loaded_.files), and
    // the new index of each file: kNoFile when it is not visited.
    std::vector<std::uint32_t> order_;
    std::vector<std::uint32_t> new_index_;
};

Deck DeckOrder::make_deck() {
    visit_files();
    use_new_indexes();
    return std::move(deck_);
}

// Visits the files in the order of the deck. The first visit of a file
// gives it its place and its path.
void DeckOrder::visit_files() {
    new_index_.assign(loaded_.files.size(), kNoFile);

    // The visits to make, the next one last. A list, not calls on the
    // stack: a chain of includes can be very long.
    std::vector<Visit> todo;
    for (auto top = loaded_.top_files.rbegin(); top != loaded_.top_files.rend(); ++top) {
        // (a top file keeps the path that was given)
        todo.push_back(Visit{*top, loaded_.files[*top]->path});
    }
    std::vector<Visit> included;
    while (!todo.empty()) {
        Visit visit = std::move(todo.back());
        todo.pop_back();
        if (new_index_[visit.file] != kNoFile) continue; // visited already
        new_index_[visit.file] = static_cast<std::uint32_t>(order_.size());
        order_.push_back(visit.file);

        SourceFile& file = *loaded_.files[visit.file];
        file.path = std::move(visit.path);
        included.clear();
        take_includes(file.root, folder_of(file.path), included);
        todo.insert(todo.end(), std::make_move_iterator(included.rbegin()),
                    std::make_move_iterator(included.rend()));
    }
}

// Makes the results of the include lines of `scope`, a scope of a file in
// `folder`, and adds the files that they read to `included`, in the order
// of the lines. (This calls itself for the body of each `.subckt`, which
// the parser nests 256 deep at most.)
void DeckOrder::take_includes(Scope& scope, const std::string& folder,
                              std::vector<Visit>& included) {
    for (Record record : scope.order) {
        if (record.kind == RecordKind::Subckt) {
            take_includes(scope.subckts[record.index].body, folder, included);
        } else if (record.kind == RecordKind::Include) {
            Include& include = scope.includes[record.index];
            const LoadedInclude& line = loaded_.includes[include.request];
            // The path as this line spells it
            std::string path = line.where.in_including_folder
                                   ? join_path(folder, line.where.name)
                                   : line.where.path;
            IncludeResult result;
            auto failure = loaded_.failed.find(line.file);
            if (failure == loaded_.failed.end()) {
                result.file = line.file; // (use_new_indexes sets the new index)
                included.push_back(Visit{line.file, std::move(path)});
            } else {
                result.error = error_of(failure->second, line, path);
                result.section = loaded_.files[line.file]->section;
                result.path = std::move(path);
            }
            include.request = static_cast<std::uint32_t>(deck_.includes.size());
            deck_.includes.push_back(std::move(result));
        }
    }
}

Diagnostic DeckOrder::error_of(const ReadFailure& failure, const LoadedInclude& line,
                               const std::string& path) const {
    Diagnostic error = failure.no_section
                           ? messages::no_lib_section(path, loaded_.files[line.file]->section)
                           : messages::io(failure.reason);
    error.pos = line.pos;
    return error;
}

void DeckOrder::use_new_indexes() {
    deck_.files.reserve(order_.size());
    for (std::uint32_t old_index : order_) {
        deck_.files.push_back(std::move(loaded_.files[old_index]));
    }
    for (std::uint32_t top : loaded_.top_files) deck_.top_files.push_back(new_index_[top]);
    for (IncludeResult& result : deck_.includes) {
        if (result.ok()) result.file = new_index_[result.file];
    }
}

} // namespace

Deck put_in_deck_order(LoadedDeck loaded) {
    DeckOrder order(std::move(loaded));
    return order.make_deck();
}

} // namespace spice
