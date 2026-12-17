// The C header spice/editor.h: the tables of a document as pointers into
// it. No exception leaves it: one of the standard library (no memory left)
// gives a null document.
#include "spice/editor.h"

#include <cstdint>
#include <exception>
#include <optional>
#include <string_view>
#include <string>
#include <vector>

#include "c_text.h"
#include "command_names.h"
#include "editor/document.h"
#include "editor/places.h"

using spice::str_of;
using spice::view_of;
using spice::editor::Document;
using spice::editor::Fault;
using spice::editor::File;
using spice::editor::OutlineEntry;
using spice::editor::TextPlace;

struct spice_document {
    Document document;
    // The files and faults of `document` as the header gives them.
    std::vector<spice_document_file> files;
    std::vector<spice_symbol> symbols;
    std::vector<spice_fault> faults;
    spice_document_view view;
};

namespace {

spice_document_file view_of_file(const File& file) {
    spice_document_file view = {};
    view.path = str_of(file.path);
    if (!file.section.empty()) view.section = str_of(file.section);
    view.text = str_of(file.text);
    view.level = file.level;
    view.base_line = file.base_line;
    view.has_title = file.has_title;
    view.title = file.title;
    view.sites = file.sites.data();
    view.site_count = file.sites.size();
    view.statements = file.statements.data();
    view.statement_count = file.statements.size();
    view.extents = file.extents.data();
    view.extent_count = file.extents.size();
    view.includes = file.includes.data();
    view.include_count = file.includes.size();
    view.values = file.values.data();
    view.value_count = file.values.size();
    return view;
}

spice_text_range range_of(const File& file, spice_span span) {
    TextPlace start = spice::editor::place_of(file, span.start);
    TextPlace end = spice::editor::place_of(file, span.start + span.len);
    return {{start.line, start.column}, {end.line, end.column}};
}

spice_symbol symbol_of(const Document& document, const OutlineEntry& entry) {
    const File& file = document.files[entry.file];
    spice_symbol symbol = {};
    symbol.kind = entry.kind;
    symbol.parent = entry.parent;
    symbol.file = entry.file;
    symbol.name = str_of(entry.name);
    symbol.detail = str_of(entry.detail);
    symbol.range = range_of(file, entry.range);
    symbol.selection = range_of(file, entry.selection);
    return symbol;
}

// The document does not change from here on.
void set_view(spice_document& loaded) {
    const Document& document = loaded.document;
    for (const File& file : document.files) loaded.files.push_back(view_of_file(file));
    for (const OutlineEntry& entry : document.outline) {
        loaded.symbols.push_back(symbol_of(document, entry));
    }
    for (const Fault& fault : document.faults) {
        loaded.faults.push_back(
            {fault.file, fault.warning, fault.start, fault.end, str_of(fault.message)});
    }
    spice_document_view& view = loaded.view;
    view = {};
    view.files = loaded.files.data();
    view.file_count = loaded.files.size();
    view.levels = document.levels.data();
    view.level_count = document.levels.size();
    view.defs = document.defs.data();
    view.def_count = document.defs.size();
    view.globals = document.globals.data();
    view.global_count = document.globals.size();
    view.arguments = document.arguments.data();
    view.functions = document.functions.data();
    view.function_count = document.functions.size() - 1;
    view.symbols = loaded.symbols.data();
    view.symbol_count = loaded.symbols.size();
    view.faults = loaded.faults.data();
    view.fault_count = loaded.faults.size();
}

} // namespace

extern "C" {

spice_document* spice_document_load(const spice_document_options* options) {
    spice_document* loaded = nullptr;
    try {
        spice::editor::Options read;
        read.path = std::string(view_of(options->path));
        for (std::size_t k = 0; k < options->section_count; ++k) {
            read.sections.emplace_back(view_of(options->sections[k]));
        }
        read.supply = spice::supply_of(options->supply, options->supply_context);
        loaded = new spice_document;
        loaded->document = spice::editor::load(read);
        set_view(*loaded);
        return loaded;
    } catch (const std::exception&) {
        delete loaded;
        return nullptr;
    }
}

const spice_document_view* spice_document_view_of(const spice_document* document) {
    return &document->view;
}

void spice_free_document(spice_document* document) { delete document; }

spice_text_place spice_document_place(const spice_document* document, size_t file,
                                      size_t offset) {
    TextPlace place = spice::editor::place_of(document->document.files[file], offset);
    return {place.line, place.column};
}

size_t spice_document_offset(const spice_document* document, size_t file,
                             spice_text_place place) {
    std::optional<std::size_t> offset =
        spice::editor::offset_of(document->document.files[file], {place.line, place.column});
    return offset ? *offset : SIZE_MAX;
}

uint32_t spice_document_end_line(const spice_document* document, size_t file) {
    return spice::editor::end_line(document->document.files[file]);
}

spice_str spice_document_line(const spice_document* document, size_t file, uint32_t line) {
    std::optional<std::string_view> text =
        spice::editor::written_line(document->document.files[file], line);
    if (!text) return {nullptr, 0};
    // (an empty line is not null)
    return {text->empty() ? "" : text->data(), text->size()};
}

spice_str spice_canonical_command(spice_str command) {
    return str_of(spice::canonical_command(view_of(command)));
}

} // extern "C"
