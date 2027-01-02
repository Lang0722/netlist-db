// The DSPF files of a netlist, read on first use.
#include "dspf/files.h"

#include <algorithm>
#include <unordered_set>

#include "netlist/level_nets.h"
#include "netlist/level_walk.h"

namespace spice::dspf {

namespace {

// The files included at `level`, its branches and the bodies it holds, in
// netlist order, each once
void included_at(const Level& level, std::vector<const SourceFile*>& out) {
    std::unordered_set<const SourceFile*> seen;
    for_each_level(level, [&](const Level& at) {
        for (const SourceFile* file : at.files) {
            if (seen.insert(file).second) out.push_back(file);
        }
    });
}

// The names of the elements, their nodes and the ports of a level, with its
// branches
void names_at(const Level& level, std::vector<std::string_view>& out) {
    for_each_branch(level, [&](const Level& at) {
        for (const ElementLine& line : at.elements) {
            out.push_back(line.name());
            line_nodes(line, out);
        }
    });
}

} // namespace

DspfFiles::DspfFiles(const Deck& deck, const Netlist& netlist, const TopLevel& top,
                     const SubcktDef* root)
    : netlist_(netlist), top_(top), root_(root) {
    const std::vector<IncludedFile> all = dspf::included_files(deck);
    if (all.empty()) return;
    std::vector<const SourceFile*> files;
    included_at(netlist_.top, files);
    for (const SourceFile* file : files) {
        const auto read = std::find_if(all.begin(), all.end(),
                                       [&](const IncludedFile& one) { return one.file == file; });
        if (read != all.end()) files_.push_back(*read);
    }
}

const std::vector<IncludedDspf>& DspfFiles::included() {
    if (!attached_) {
        attached_ = true;
        included_ = attach_included(netlist_, files_);
    }
    return included_;
}

std::vector<const IncludedDspf*> DspfFiles::included_in(const SubcktDef* def) {
    std::vector<const IncludedDspf*> of_def;
    for (const IncludedDspf& dspf : included()) {
        if (dspf.def() == def) of_def.push_back(&dspf);
    }
    return of_def;
}

const IncludedDspf* DspfFiles::flattening(const SubcktDef* def, std::string_view prefix) {
    const std::vector<const IncludedDspf*> of_def = included_in(def);
    if (of_def.empty()) return nullptr;
    for (const IncludedDspf* dspf : of_def) {
        if (dspf->flattens(prefix)) return dspf;
    }
    auto known = model_prefixes_.find(def);
    if (known == model_prefixes_.end()) {
        std::vector<std::string_view> names;
        names_at(def != nullptr ? def->body : netlist_.top, names);
        if (def != nullptr) {
            for (Span port : def->def->ports) names.push_back(text_of(def->file->text, port));
        }
        NameSet prefixes;
        for (std::string_view name : names) {
            add_prefixes(name, of_def.front()->chars().divider, prefixes);
        }
        known = model_prefixes_.emplace(def, std::move(prefixes)).first;
    }
    return known->second.has(prefix) ? of_def.front() : nullptr;
}

const ParasiticLines* DspfFiles::parasitics(const IncludedFile& file, ReadError& error) {
    Lines& lines = lines_[&file];
    if (!lines.read) {
        lines.read = true;
        if (!read_parasitics(file, lines.lines, lines.error)) lines.lines = ParasiticLines{};
    } else if (!lines.failed()) {
        error = ReadError{};
        return file.read->source.check(error) ? &lines.lines : nullptr;
    }
    error = lines.error;
    return lines.failed() ? nullptr : &lines.lines;
}

bool DspfFiles::parasitic_named(const SubcktDef* def, std::string_view name,
                                const IncludedDspf*& dspf, const ParasiticLine*& line,
                                ReadError& error) {
    dspf = nullptr;
    line = nullptr;
    for (const IncludedDspf* of_def : included_in(def)) {
        if (parasitics(of_def->file(), error) == nullptr) return false;
        ParasiticLines& lines = lines_[&of_def->file()].lines;
        if (lines.by_name.empty()) lines.index_names();
        line = lines.named(name, *of_def);
        if (line != nullptr) {
            dspf = of_def;
            return true;
        }
    }
    return true;
}

const std::vector<BackAnnotated>& DspfFiles::back_annotated() {
    if (!back_annotated_read_) {
        back_annotated_read_ = true;
        back_annotated_ = read_back_annotated(netlist_, top_, root_);
    }
    return back_annotated_;
}

Changed DspfFiles::changed() const {
    Changed all = Changed::No;
    for (const BackAnnotated& one : back_annotated_) {
        all = std::max(all, one.source.stamp.changed(FileStamp::of(one.source.path)));
    }
    return all;
}

} // namespace spice::dspf
