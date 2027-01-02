// The JSON of the protocol.
#include "lsp/protocol.h"

#include "lsp/rpc.h"

namespace spice::lsp {

namespace {

void write_position(JsonWriter& json, Position position) {
    json.begin_object();
    json.key("line");
    json.number(position.line);
    json.key("character");
    json.number(position.character);
    json.end_object();
}

// The URI of the document of `deck`, or null
void write_root(JsonWriter& json, const Deck& deck) {
    json.key("root");
    if (const std::string* uri = deck.root_uri()) {
        json.string(*uri);
    } else {
        json.null();
    }
}

// The symbol kinds of the protocol
std::uint64_t symbol_kind(editor::SymbolKind kind) {
    switch (kind) {
    case editor::SymbolKind::Subckt: return 2;    // Module
    case editor::SymbolKind::Section: return 3;   // Namespace
    case editor::SymbolKind::Func: return 12;     // Function
    case editor::SymbolKind::Param: return 14;    // Constant
    case editor::SymbolKind::Instance: return 19; // Object
    case editor::SymbolKind::Model: return 23;    // Struct
    default: return 8;                            // Field: a device, or those left out
    }
}

void write_symbol(JsonWriter& json, const Deck& deck, std::uint32_t entry,
                  const std::vector<std::vector<std::uint32_t>>& children) {
    const editor::OutlineEntry& symbol = deck.language->document().outline[entry];
    json.begin_object();
    json.key("name");
    json.string(symbol.name);
    json.key("detail");
    json.string(symbol.detail);
    json.key("kind");
    json.number(symbol_kind(symbol.kind));
    json.key("range");
    write_range(json, deck, symbol.file, symbol.range.start, symbol.range.start + symbol.range.len);
    json.key("selectionRange");
    write_range(json, deck, symbol.file, symbol.selection.start,
                symbol.selection.start + symbol.selection.len);
    json.key("children");
    json.begin_array();
    for (std::uint32_t child : children[entry]) write_symbol(json, deck, child, children);
    json.end_array();
    json.end_object();
}

} // namespace

bool position_of(const Value& value, Position& position) {
    std::optional<std::uint64_t> line = value["line"].natural();
    std::optional<std::uint64_t> character = value["character"].natural();
    if (!line || !character) return false;
    position = {static_cast<std::uint32_t>(*line), static_cast<std::uint32_t>(*character)};
    return true;
}

void write_range(JsonWriter& json, const Deck& deck, std::uint32_t file, std::size_t start,
                 std::size_t end) {
    json.begin_object();
    json.key("start");
    write_position(json, deck.position(file, start));
    json.key("end");
    write_position(json, deck.position(file, end));
    json.end_object();
}

void write_location(JsonWriter& json, const Deck& deck, std::uint32_t file, Span span) {
    json.begin_object();
    json.key("uri");
    json.string(deck.files[file].uri);
    json.key("range");
    write_range(json, deck, file, span.start, span.end());
    json.end_object();
}

std::string publish_diagnostics(std::string_view uri, const Deck* deck,
                                const std::vector<const editor::Fault*>& faults) {
    JsonWriter json;
    begin_notification(json, "textDocument/publishDiagnostics");
    json.begin_object();
    json.key("uri");
    json.string(uri);
    json.key("diagnostics");
    json.begin_array();
    for (const editor::Fault* fault : faults) {
        json.begin_object();
        json.key("range");
        write_range(json, *deck, fault->file, fault->start, fault->end);
        json.key("severity");
        // 2: Warning, 1: Error
        json.number(fault->warning ? 2 : 1);
        json.key("source");
        json.string("netlist");
        json.key("message");
        json.string(fault->message);
        json.end_object();
    }
    json.end_array();
    json.end_object();
    json.end_object();
    return json.take();
}

void write_outline(JsonWriter& json, const Deck& deck) {
    const std::vector<editor::OutlineEntry>& outline = deck.language->document().outline;
    // (an entry comes before those inside it)
    std::vector<std::vector<std::uint32_t>> children(outline.size());
    std::vector<std::uint32_t> top;
    for (std::uint32_t entry = 0; entry < outline.size(); ++entry) {
        std::uint32_t parent = outline[entry].parent;
        (parent == editor::kNone ? top : children[parent]).push_back(entry);
    }
    json.begin_array();
    for (std::uint32_t entry : top) write_symbol(json, deck, entry, children);
    json.end_array();
}

void write_fold(JsonWriter& json, const language::Fold& fold) {
    json.begin_object();
    json.key("startLine");
    json.number(fold.start);
    json.key("endLine");
    json.number(fold.end);
    if (fold.kind == language::FoldKind::Comment) {
        json.key("kind");
        json.string("comment");
    }
    json.end_object();
}

void write_call_item(JsonWriter& json, const Deck& deck, const language::CallItem& item) {
    std::uint64_t kind = 2;                                  // Module
    if (item.stands == language::Stands::TopLevel) kind = 1; // File
    if (item.stands == language::Stands::Line) kind = 19;    // Object
    json.begin_object();
    json.key("name");
    json.string(item.name);
    json.key("detail");
    json.string(item.detail);
    json.key("kind");
    json.number(kind);
    json.key("uri");
    json.string(deck.files[item.file].uri);
    json.key("range");
    write_range(json, deck, item.file, item.range.start, item.range.end());
    json.key("selectionRange");
    write_range(json, deck, item.file, item.selection.start, item.selection.end());
    json.key("data");
    json.begin_object();
    write_root(json, deck);
    json.key("cell");
    json.string(language::stands_name(item.stands));
    json.end_object();
    json.end_object();
}

void write_call(JsonWriter& json, const Deck& deck, const language::Call& call,
                std::string_view end, std::uint32_t holder) {
    json.begin_object();
    json.key(end);
    write_call_item(json, deck, call.item);
    json.key("fromRanges");
    json.begin_array();
    for (Span line : call.lines) write_range(json, deck, holder, line.start, line.end());
    json.end_array();
    json.end_object();
}

void write_highlight(JsonWriter& json, const Deck& deck, const language::Highlight& mark) {
    json.begin_object();
    json.key("range");
    write_range(json, deck, mark.file, mark.span.start, mark.span.end());
    json.key("kind");
    // 3: Write, 2: Read
    json.number(mark.defined ? 3 : 2);
    json.end_object();
}

void write_net_item(JsonWriter& json, const Deck& deck, std::string_view name,
                    std::string_view detail, std::uint32_t file, Span span, bool is_net) {
    json.begin_object();
    json.key("name");
    json.string(name);
    json.key("detail");
    json.string(detail);
    json.key("kind");
    // 13: Variable
    json.number(13);
    json.key("uri");
    json.string(deck.files[file].uri);
    json.key("range");
    write_range(json, deck, file, span.start, span.end());
    json.key("selectionRange");
    write_range(json, deck, file, span.start, span.end());
    json.key("data");
    json.begin_object();
    write_root(json, deck);
    json.key("net");
    json.boolean(is_net);
    json.end_object();
    json.end_object();
}

void write_hover(JsonWriter& json, std::string_view text) {
    json.begin_object();
    json.key("contents");
    json.begin_object();
    json.key("kind");
    json.string("markdown");
    json.key("value");
    json.string(text);
    json.end_object();
    json.end_object();
}

void write_inlay_hint(JsonWriter& json, const Deck& deck, const language::Hint& hint) {
    json.begin_object();
    json.key("position");
    write_position(json, deck.position(hint.file, hint.offset));
    json.key("label");
    json.string(hint.label);
    if (hint.kind == language::Hint::Kind::PinName) {
        json.key("kind");
        // 2: Parameter
        json.number(2);
        json.key("paddingRight");
    } else {
        json.key("paddingLeft");
    }
    json.boolean(true);
    json.end_object();
}

void write_capabilities(JsonWriter& json, bool inlay_hints) {
    json.begin_object();
    json.key("capabilities");
    json.begin_object();
    json.key("textDocumentSync");
    json.begin_object();
    json.key("openClose");
    json.boolean(true);
    json.key("change");
    // 2: what changed in the text, and not the whole text (1)
    json.number(2);
    json.key("save");
    json.boolean(true);
    json.end_object();
    for (const char* provider :
         {"documentSymbolProvider", "foldingRangeProvider", "definitionProvider",
          "declarationProvider", "referencesProvider", "documentHighlightProvider", "hoverProvider",
          "callHierarchyProvider",
          // (the nets through the cells: there is no request for a tree of
          // another kind)
          "typeHierarchyProvider"}) {
        json.key(provider);
        json.boolean(true);
    }
    json.key("inlayHintProvider");
    json.boolean(inlay_hints);
    json.end_object();
    json.key("serverInfo");
    json.begin_object();
    json.key("name");
    json.string("netlist-lsp");
    json.key("version");
    json.string(SPICE_VERSION);
    json.end_object();
    json.end_object();
}

} // namespace spice::lsp
