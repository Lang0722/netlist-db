// The folds and the split of spice/editor.h. No exception leaves it: one of
// the standard library (no memory left) gives a null result.
#include <cstdint>
#include <exception>
#include <string>
#include <vector>

#include "c_text.h"
#include "language/folds.h"
#include "language/split.h"
#include "spice/editor.h"

using spice::str_of;
using spice::view_of;

struct spice_folds {
    std::vector<spice_fold> folds;
};

struct spice_split {
    spice::language::SplitPlan plan;
    std::vector<spice_split_file> files;
    std::vector<spice_split_long> long_pieces;
    spice_split_view view;
};

namespace {

spice_split_size size_of(spice::language::SplitSize size) { return {size.bytes, size.lines}; }

// The plan does not change from here on.
void set_view(spice_split& split) {
    for (const spice::language::SplitFile& file : split.plan.files) {
        split.files.push_back({str_of(file.name), str_of(file.text), size_of(file.size)});
    }
    for (const spice::language::SplitLong& piece : split.plan.long_pieces) {
        split.long_pieces.push_back({piece.file, piece.line, size_of(piece.size)});
    }
    spice_split_view& view = split.view;
    view = {};
    view.files = split.files.data();
    view.file_count = split.files.size();
    view.long_pieces = split.long_pieces.data();
    view.long_count = split.long_pieces.size();
    if (!split.plan.error.empty()) view.error = str_of(split.plan.error);
}

} // namespace

extern "C" {

spice_folds* spice_folds_of(spice_str text, size_t limit) {
    spice_folds* found = nullptr;
    try {
        using spice::language::Fold;
        std::vector<Fold> folds = spice::language::folds_of(std::string(view_of(text)));
        folds = spice::language::within(std::move(folds), limit);
        found = new spice_folds;
        for (const Fold& fold : folds) {
            bool comment = fold.kind == spice::language::FoldKind::Comment;
            found->folds.push_back({fold.start, fold.end, comment});
        }
        return found;
    } catch (const std::exception&) {
        delete found;
        return nullptr;
    }
}

const spice_fold* spice_folds_view(const spice_folds* folds, size_t* count) {
    *count = folds->folds.size();
    return folds->folds.data();
}

void spice_free_folds(spice_folds* folds) { delete folds; }

spice_split* spice_split_plan(spice_str path, spice_str name, spice_str text,
                              spice_split_size limit) {
    spice_split* split = nullptr;
    try {
        split = new spice_split;
        split->plan = spice::language::split_plan(view_of(path), view_of(name), view_of(text),
                                                  {limit.bytes, limit.lines});
        set_view(*split);
        return split;
    } catch (const std::exception&) {
        delete split;
        return nullptr;
    }
}

const spice_split_view* spice_split_view_of(const spice_split* split) { return &split->view; }

void spice_free_split(spice_split* split) { delete split; }

bool spice_split_names(spice_str original, spice_str file) {
    return spice::language::is_split_file(view_of(original), view_of(file));
}

} // extern "C"
