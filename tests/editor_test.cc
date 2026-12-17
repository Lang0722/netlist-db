// What an editor reads of a parse (spice/editor.h): the levels and the
// definitions of a document, the words of its files, its outline and its
// diagnostics, `.lib` sections parsed for themselves, and supplied texts.
#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "spice/editor.h"
#include "temp_folder.h"

using std::string;
using std::string_view;

namespace {

spice_str arg(string_view text) { return {text.data(), text.size()}; }
string_view view(spice_str text) { return {text.text, text.size}; }

// A loaded document, freed with it
struct Loaded {
    spice_document* document = nullptr;
    const spice_document_view* tables = nullptr;

    explicit Loaded(const string& path, spice_supply supply = nullptr, void* context = nullptr) {
        spice_document_options options{};
        options.path = arg(path);
        options.supply = supply;
        options.supply_context = context;
        document = spice_document_load(&options);
        tables = spice_document_view_of(document);
    }
    ~Loaded() { spice_free_document(document); }
    Loaded(const Loaded&) = delete;
    Loaded& operator=(const Loaded&) = delete;

    const spice_document_file& file(std::size_t number) const { return tables->files[number]; }
    string_view text(std::uint32_t file, std::size_t start, std::size_t len) const {
        return view(tables->files[file].text).substr(start, len);
    }
    string_view text(std::uint32_t file, spice_span span) const {
        return text(file, span.start, span.len);
    }
    string_view name(const spice_def& def) const { return text(def.file, def.name); }
    // The text of `range`, places of file `file` as it is written
    string_view text(std::uint32_t file, spice_text_range range) const {
        std::size_t start = spice_document_offset(document, file, range.start);
        std::size_t end = spice_document_offset(document, file, range.end);
        return text(file, start, end - start);
    }

    // The first site of file `file` whose word is `word` and whose kind
    // is `kind`, or null
    const spice_site* site(std::uint32_t file, string_view word, spice_site_kind kind) const {
        const spice_document_file& of = tables->files[file];
        for (std::size_t s = 0; s < of.site_count; ++s) {
            const spice_site& site = of.sites[s];
            bool is_kind = (site.kind_and_pin & 0xff) == static_cast<std::uint32_t>(kind);
            if (is_kind && text(file, site.start, site.len) == word) return &of.sites[s];
        }
        return nullptr;
    }

    // The number of the first definition named `name` of kind `kind`, or
    // SPICE_NONE
    std::uint32_t def(string_view name, spice_def_kind kind) const {
        for (std::uint32_t d = 0; d < tables->def_count; ++d) {
            const spice_def& def = tables->defs[d];
            if (def.kind == static_cast<std::uint32_t>(kind) && this->name(def) == name) return d;
        }
        return SPICE_NONE;
    }
};

const char* const kDeck = "* title\n"
                          ".param vdd=1.8\n"
                          ".model nch nmos level=54 vth0=0.4\n"
                          ".global vdd\n"
                          ".subckt inv a y vdd vss wn=1u\n"
                          ".param half='wn/2'\n"
                          "mn y a vss vss nch w=wn\n"
                          "+ l=0.1u\n"
                          "r1 a y rmod\n"
                          "c1 a y '2*half'\n"
                          ".ends\n"
                          ".param f(x,y)='x+y'\n"
                          ".include 'sub.sp'\n"
                          ".inc 'gone.sp'\n"
                          "x1 in out vdd 0 inv wn=2u\n"
                          ".bogus 1 2\n"
                          ".alter\n"
                          ".param vdd=1.2\n"
                          ".end\n";

// Writes the deck `main.sp`, which includes `sub.sp` and a file that is not
// there, and gives its path.
string write_deck(const TempFolder& files) {
    files.write("sub.sp", ".subckt leaf p q\nr1 p q 1k\n.ends\n");
    return files.write("main.sp", kDeck).string();
}

// The text that the first diagnostic of the one-line deck `line` marks
string marked(const TempFolder& files, string_view line) {
    const Loaded loaded(files.write("main.sp", "* wrong\n" + string(line) + "\n").string());
    if (loaded.tables->fault_count == 0) return {};
    const spice_fault& fault = loaded.tables->faults[0];
    return string(loaded.text(0, fault.start, fault.end - fault.start));
}

// Gives the text of `main.sp` that an editor holds, and no other file.
bool supply_main(void* context, spice_str path, spice_supplied* supplied) {
    const string_view asked = view(path);
    if (asked.size() < 7 || asked.substr(asked.size() - 7) != "main.sp") return false;
    const string& text = *static_cast<const string*>(context);
    spice_supplied_bytes(supplied, arg(text));
    return true;
}

} // namespace

TEST(EditorDocument, FilesOfADocument) {
    const TempFolder files;
    const Loaded loaded(write_deck(files));
    const spice_document_view& tables = *loaded.tables;

    // the document, the file that it includes, and last the file that
    // cannot be read: it has no text, and no level reads it
    ASSERT_EQ(tables.file_count, 3u);
    EXPECT_EQ(view(loaded.file(0).path), files.file("main.sp"));
    EXPECT_EQ(view(loaded.file(0).text), kDeck);
    EXPECT_EQ(loaded.file(0).section.text, nullptr);
    EXPECT_TRUE(loaded.file(0).has_title);
    EXPECT_EQ(loaded.text(0, loaded.file(0).title), "* title");
    EXPECT_EQ(view(loaded.file(1).path), files.file("sub.sp"));
    EXPECT_FALSE(loaded.file(1).has_title);
    EXPECT_EQ(loaded.file(1).base_line, 0u);
    EXPECT_EQ(view(loaded.file(2).path), files.file("gone.sp"));
    EXPECT_EQ(loaded.file(2).text.size, 0u);
    EXPECT_EQ(loaded.file(2).level, SPICE_NONE);

    // an include line knows its file
    ASSERT_EQ(loaded.file(0).include_count, 2u);
    EXPECT_EQ(loaded.file(0).includes[0].line, 13u);
    EXPECT_EQ(loaded.file(0).includes[0].target, 1u);
    EXPECT_EQ(loaded.file(0).includes[1].line, 14u);
    EXPECT_EQ(loaded.file(0).includes[1].target, SPICE_NONE);
}

TEST(EditorDocument, LevelsAndDefinitions) {
    const TempFolder files;
    const Loaded loaded(write_deck(files));
    const spice_document_view& tables = *loaded.tables;

    // a subckt: its body is a level inside the level that holds it, and
    // its ports are the definitions right after it
    const std::uint32_t inv = loaded.def("inv", SPICE_DEF_SUBCKT);
    ASSERT_NE(inv, SPICE_NONE);
    const spice_def& subckt = tables.defs[inv];
    EXPECT_EQ(subckt.level, loaded.file(0).level);
    EXPECT_EQ(subckt.ports, 4u);
    EXPECT_EQ(tables.levels[subckt.level].parent, SPICE_NONE);
    EXPECT_EQ(tables.levels[subckt.body].parent, subckt.level);
    EXPECT_EQ(tables.levels[subckt.body].owner, inv);
    const string_view body = loaded.text(0, subckt.text);
    EXPECT_EQ(body.substr(0, 11), ".subckt inv");
    EXPECT_EQ(body.substr(body.size() - 6), ".ends\n");
    const char* const ports[] = {"a", "y", "vdd", "vss"};
    for (std::uint32_t p = 0; p < 4; ++p) {
        const spice_def& port = tables.defs[inv + 1 + p];
        EXPECT_EQ(port.kind, SPICE_DEF_PORT);
        EXPECT_EQ(loaded.name(port), ports[p]);
        EXPECT_EQ(port.level, subckt.body);
    }
    // a parameter of the `.subckt` line and one of the body are of the body
    EXPECT_EQ(tables.defs[loaded.def("wn", SPICE_DEF_PARAM)].level, subckt.body);
    EXPECT_EQ(tables.defs[loaded.def("half", SPICE_DEF_PARAM)].level, subckt.body);
    EXPECT_EQ(tables.defs[loaded.def("nch", SPICE_DEF_MODEL)].level, subckt.level);
    EXPECT_EQ(tables.defs[loaded.def("f", SPICE_DEF_FUNC)].level, subckt.level);

    // the body is an extent of its file
    ASSERT_EQ(loaded.file(0).extent_count, 2u);
    EXPECT_EQ(loaded.file(0).extents[0].start, subckt.text.start);
    EXPECT_EQ(loaded.file(0).extents[0].level, subckt.body);

    // an included file is read into the level of its include line
    const spice_def& leaf = tables.defs[loaded.def("leaf", SPICE_DEF_SUBCKT)];
    EXPECT_EQ(leaf.file, 1u);
    EXPECT_EQ(leaf.level, subckt.level);
    EXPECT_EQ(loaded.file(1).level, subckt.level);

    // the statements after `.alter` are a level of their own, to the end
    // of the file
    const spice_def& altered = tables.defs[tables.def_count - 1];
    EXPECT_EQ(loaded.name(altered), "vdd");
    EXPECT_NE(altered.level, subckt.level);
    EXPECT_EQ(tables.levels[altered.level].parent, subckt.level);
    EXPECT_EQ(tables.levels[altered.level].owner, SPICE_NONE);
    EXPECT_EQ(loaded.file(0).extents[1].level, altered.level);
    EXPECT_EQ(loaded.file(0).extents[1].end, loaded.file(0).text.size);

    // the names of `.global`, and the arguments of a function
    ASSERT_EQ(tables.global_count, 1u);
    EXPECT_EQ(loaded.text(0, tables.globals[0].start, tables.globals[0].len), "vdd");
    ASSERT_EQ(tables.function_count, 1u);
    EXPECT_EQ(tables.functions[1] - tables.functions[0], 2u);
    EXPECT_EQ(loaded.text(0, tables.arguments[0]), "x");
    EXPECT_EQ(loaded.text(0, tables.arguments[1]), "y");
}

TEST(EditorDocument, WordsOfAFile) {
    const TempFolder files;
    const Loaded loaded(write_deck(files));
    const spice_document_file& file = loaded.file(0);
    const std::uint32_t body = loaded.tables->defs[loaded.def("inv", SPICE_DEF_SUBCKT)].body;

    // the sites are in the order of the text
    for (std::size_t s = 1; s < file.site_count; ++s) {
        EXPECT_LE(file.sites[s - 1].start, file.sites[s].start);
    }

    // an `X` line: its name, its pins with their numbers, its subckt, its key
    EXPECT_NE(loaded.site(0, "x1", SPICE_SITE_ELEMENT), nullptr);
    const spice_site* callee = loaded.site(0, "inv", SPICE_SITE_CALLEE);
    const spice_site* first = loaded.site(0, "in", SPICE_SITE_PIN);
    const spice_site* last = loaded.site(0, "0", SPICE_SITE_PIN);
    const spice_site* key = loaded.site(0, "wn", SPICE_SITE_KEY);
    ASSERT_NE(callee, nullptr);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(last, nullptr);
    ASSERT_NE(key, nullptr);
    EXPECT_EQ(first->kind_and_pin >> 8, 0u);
    EXPECT_EQ(last->kind_and_pin >> 8, 3u);
    EXPECT_EQ(first->level, file.level);
    // the pins, the subckt name and the key share the statement of their line
    EXPECT_EQ(first->of, last->of);
    EXPECT_EQ(first->of, callee->of);
    EXPECT_EQ(first->of, key->of);
    const spice_statement& x_line = file.statements[first->of];
    EXPECT_EQ(loaded.text(0, x_line.element_start, x_line.element_len), "x1");
    EXPECT_EQ(loaded.text(0, x_line.callee_start, x_line.callee_len), "inv");

    // a device: its nodes, its model, a key of a `+` line, a value
    const spice_site* node = loaded.site(0, "y", SPICE_SITE_NODE);
    ASSERT_NE(node, nullptr);
    EXPECT_EQ(node->level, body);
    EXPECT_NE(loaded.site(0, "nch", SPICE_SITE_MODEL), nullptr);
    const spice_site* length = loaded.site(0, "l", SPICE_SITE_KEY);
    ASSERT_NE(length, nullptr);
    const spice_statement& m_line = file.statements[length->of];
    EXPECT_EQ(loaded.text(0, m_line.element_start, m_line.element_len), "mn");
    EXPECT_EQ(m_line.callee_len, 0u);
    EXPECT_NE(loaded.site(0, "wn", SPICE_SITE_EXPR), nullptr);
    EXPECT_NE(loaded.site(0, "wn/2", SPICE_SITE_EXPR), nullptr);
    // the value of an R, C or L line can be the name of a model
    EXPECT_NE(loaded.site(0, "rmod", SPICE_SITE_MODEL_OR_VALUE), nullptr);
    EXPECT_NE(loaded.site(0, "2*half", SPICE_SITE_MODEL_OR_VALUE), nullptr);
    // a card, and a function with its number
    EXPECT_NE(loaded.site(0, "vth0", SPICE_SITE_CARD_KEY), nullptr);
    const spice_site* function = loaded.site(0, "x+y", SPICE_SITE_FUNCTION);
    ASSERT_NE(function, nullptr);
    EXPECT_EQ(function->of, 0u);

    // the values that an editor can evaluate, in the order of their ends
    ASSERT_EQ(file.value_count, 4u);
    const spice_value_site* values = file.values;
    EXPECT_EQ(values[0].owner_kind, SPICE_VALUE_PARAM);
    EXPECT_EQ(loaded.text(0, values[0].owner_start, values[0].owner_len), "half");
    EXPECT_EQ(values[1].owner_kind, SPICE_VALUE_ELEMENT_KEY);
    EXPECT_EQ(loaded.text(0, values[1].owner_start, values[1].owner_len), "mn");
    EXPECT_EQ(loaded.text(0, values[1].key_start, values[1].key_len), "w");
    EXPECT_EQ(values[2].owner_kind, SPICE_VALUE_ELEMENT);
    EXPECT_EQ(loaded.text(0, values[2].owner_start, values[2].owner_len), "r1");
    EXPECT_EQ(loaded.text(0, values[3].end - 8, 8), "'2*half'");
}

TEST(EditorDocument, WordsAroundSubcktsAreInTextOrder) {
    // The levels are read one after the other: the lines of the top level
    // after a subckt come before its body in the walk.
    const TempFolder files;
    const Loaded loaded(files.write("main.sp", "* order\nr1 a b ra\n.param ra=1\n"
                                                ".subckt c p q\nr2 p q rb\n.param rb=2\n.ends\n"
                                                "r3 a 0 ra\nx1 a b c\n"
                                                ".subckt d p\nr4 p 0 1\n.ends\nr5 b 0 rb\n.end\n")
                              .string());
    const spice_document_file& file = loaded.file(0);
    ASSERT_GT(file.site_count, 10u);
    for (std::size_t s = 1; s < file.site_count; ++s) {
        EXPECT_LE(file.sites[s - 1].start, file.sites[s].start);
    }
    ASSERT_GE(file.value_count, 4u);
    for (std::size_t v = 1; v < file.value_count; ++v) {
        EXPECT_LE(file.values[v - 1].end, file.values[v].end);
    }
    EXPECT_EQ(loaded.site(0, "r5", SPICE_SITE_ELEMENT)->level, file.level);
}

TEST(EditorDocument, Outline) {
    const TempFolder files;
    const Loaded loaded(write_deck(files));
    const spice_document_view& tables = *loaded.tables;

    // the subckt with what it holds, then the others in the order of the
    // text; an included file has no entry
    struct Entry {
        std::uint32_t parent;
        spice_symbol_kind kind;
        const char* name;
        const char* detail;
    };
    const std::uint32_t top = SPICE_NONE;
    const Entry expected[] = {
        {top, SPICE_SYMBOL_SUBCKT, "inv", "a y vdd vss"},
        {0, SPICE_SYMBOL_PARAM, "half", "param"},
        {0, SPICE_SYMBOL_DEVICE, "mn", "nch"},
        {0, SPICE_SYMBOL_DEVICE, "r1", ""},
        {0, SPICE_SYMBOL_DEVICE, "c1", ""},
        {top, SPICE_SYMBOL_PARAM, "vdd", "param"},
        {top, SPICE_SYMBOL_MODEL, "nch", "model"},
        {top, SPICE_SYMBOL_FUNC, "f", "function"},
        {top, SPICE_SYMBOL_INSTANCE, "x1", "inv"},
        {top, SPICE_SYMBOL_PARAM, "vdd", "param"},
    };
    const std::size_t count = sizeof(expected) / sizeof(expected[0]);
    ASSERT_EQ(tables.symbol_count, count);
    for (std::size_t s = 0; s < count; ++s) {
        SCOPED_TRACE(expected[s].name);
        const spice_symbol& symbol = tables.symbols[s];
        EXPECT_EQ(symbol.file, 0u);
        EXPECT_EQ(symbol.parent, expected[s].parent);
        EXPECT_EQ(symbol.kind, static_cast<std::uint32_t>(expected[s].kind));
        EXPECT_EQ(view(symbol.name), expected[s].name);
        EXPECT_EQ(view(symbol.detail), expected[s].detail);
        EXPECT_EQ(loaded.text(0, symbol.selection), expected[s].name);
    }
    // the text of a subckt is its whole body, to the end of its `.ends` line
    const spice_def& inv = tables.defs[loaded.def("inv", SPICE_DEF_SUBCKT)];
    EXPECT_EQ(loaded.text(0, tables.symbols[0].range), loaded.text(0, inv.text));
    // the text of an element has its `+` lines; that of a parameter is its line
    EXPECT_EQ(loaded.text(0, tables.symbols[2].range), "mn y a vss vss nch w=wn\n+ l=0.1u");
    EXPECT_EQ(loaded.text(0, tables.symbols[1].range), ".param half='wn/2'");
    EXPECT_EQ(tables.symbols[2].range.end.line, 7u);
    EXPECT_EQ(tables.symbols[2].range.end.column, 8u);
}

TEST(EditorDocument, LongOutlineCountsWhatItLeavesOut) {
    const TempFolder files;
    string text = "* many\n.subckt cell a b\nr0 a b 1\n.ends\n";
    const std::size_t elements = 20010;
    for (std::size_t r = 1; r <= elements; ++r) text += "r" + std::to_string(r) + " a b 1\n";
    const Loaded loaded(files.write("main.sp", text).string());
    const spice_document_view& tables = *loaded.tables;

    // the subckt, the element inside it, 19999 elements, and one entry
    // for the 11 that are left out
    ASSERT_EQ(tables.symbol_count, 2u + 19999 + 1);
    const spice_symbol& more = tables.symbols[tables.symbol_count - 1];
    EXPECT_EQ(more.kind, SPICE_SYMBOL_MORE);
    EXPECT_EQ(view(more.name), "\xE2\x80\xA6 11 more");
    EXPECT_EQ(more.parent, SPICE_NONE);
    EXPECT_EQ(loaded.text(0, more.selection), "r20010");
}

TEST(EditorDocument, Diagnostics) {
    const TempFolder files;
    const Loaded loaded(write_deck(files));
    const spice_document_view& tables = *loaded.tables;

    // in the order of the text: the include line whose file is not there,
    // then the command that the parser does not know, with its word
    ASSERT_EQ(tables.fault_count, 2u);
    const spice_fault& missing = tables.faults[0];
    EXPECT_EQ(missing.file, 0u);
    EXPECT_FALSE(missing.warning);
    EXPECT_EQ(missing.start, string_view(kDeck).find("\nx1 in"));
    const spice_fault& unknown = tables.faults[1];
    EXPECT_TRUE(unknown.warning);
    EXPECT_EQ(loaded.text(0, unknown.start, unknown.end - unknown.start), ".bogus");
    EXPECT_EQ(view(unknown.message), "unknown command `.bogus`: it is kept as written");
}

TEST(EditorDocument, WrongLineMarksWhereItIsWrong) {
    const TempFolder files;

    // a word that is missing at the end of the line marks the line
    EXPECT_EQ(marked(files, "r1 a"), "r1 a");
    EXPECT_EQ(marked(files, ".model m"), ".model m");
    EXPECT_EQ(marked(files, ".data d"), ".data d");
    EXPECT_EQ(marked(files, "mn"), "mn");
    // a character that cannot stand there marks itself
    EXPECT_EQ(marked(files, "r2 a ; b"), ";");
    // a line that is no element marks the line
    EXPECT_EQ(marked(files, "1x a b"), "1x a b");
    // an inductor that is no inductor marks its place
    EXPECT_EQ(marked(files, "k1 a b"), "a");
}

TEST(EditorDocument, FileWithManyDiagnostics) {
    const TempFolder files;
    string text = "* many\n";
    for (std::size_t line = 0; line < 5003; ++line) text += ".bogus\n";
    const Loaded loaded(files.write("main.sp", text).string());
    const spice_document_view& tables = *loaded.tables;

    // the first 5000, and one more that counts the rest
    ASSERT_EQ(tables.fault_count, 5001u);
    const spice_fault& rest = tables.faults[tables.fault_count - 1];
    EXPECT_TRUE(rest.warning);
    EXPECT_EQ(rest.start, 0u);
    EXPECT_EQ(rest.end, 0u);
    EXPECT_EQ(view(rest.message), "3 more problems of this file are not listed");
}

TEST(EditorDocument, SectionsOfALibrary) {
    const TempFolder files;
    files.write("models.lib", ".lib tt\n"
                              ".param corner=1\n"
                              ".lib 'models.lib' core\n"
                              ".endl tt\n"
                              ".lib core\n"
                              ".model nch nmos level=54\n"
                              ".endl core\n");
    const Loaded loaded(files.file("models.lib"));
    const spice_document_view& tables = *loaded.tables;

    // the whole file, then each section that it defines with what it
    // includes; a section that is read twice is one file
    ASSERT_EQ(tables.file_count, 3u);
    EXPECT_EQ(loaded.file(0).section.text, nullptr);
    EXPECT_FALSE(loaded.file(0).has_title);
    // (the text of a section starts at the end of its `.lib` line)
    EXPECT_EQ(view(loaded.file(1).section), "tt");
    EXPECT_EQ(loaded.file(1).base_line, 0u);
    EXPECT_EQ(view(loaded.file(1).text).substr(0, 16), "\n.param corner=1");
    EXPECT_EQ(view(loaded.file(2).section), "core");
    EXPECT_EQ(loaded.file(2).base_line, 4u);
    // `core` is read by `tt` first: into its level
    EXPECT_EQ(loaded.file(2).level, loaded.file(1).level);
    EXPECT_NE(loaded.file(1).level, loaded.file(0).level);
    ASSERT_EQ(loaded.file(1).include_count, 1u);
    EXPECT_EQ(loaded.file(1).includes[0].target, 2u);

    // each section is an entry with its outline, in the order of the files
    ASSERT_EQ(tables.symbol_count, 4u);
    const spice_symbol* symbols = tables.symbols;
    EXPECT_EQ(symbols[0].kind, SPICE_SYMBOL_SECTION);
    EXPECT_EQ(view(symbols[0].name), "lib tt");
    EXPECT_EQ(symbols[0].file, 1u);
    EXPECT_EQ(loaded.text(1, symbols[0].range), view(loaded.file(1).text));
    EXPECT_EQ(view(symbols[1].name), "corner");
    EXPECT_EQ(symbols[1].parent, 0u);
    EXPECT_EQ(view(symbols[2].name), "lib core");
    EXPECT_EQ(symbols[2].parent, SPICE_NONE);
    EXPECT_EQ(view(symbols[3].name), "nch");
    EXPECT_EQ(symbols[3].file, 2u);
    EXPECT_EQ(symbols[3].parent, 2u);
    EXPECT_EQ(tables.fault_count, 0u);
}

TEST(EditorDocument, TextOfAnEditorInPlaceOfAFile) {
    const TempFolder files;
    string edited = "* edited\n.include 'sub.sp'\nx9 a b leaf\n";
    const Loaded loaded(write_deck(files), supply_main, &edited);

    ASSERT_EQ(loaded.tables->file_count, 2u);
    EXPECT_EQ(view(loaded.file(0).text), edited);
    EXPECT_NE(loaded.site(0, "x9", SPICE_SITE_ELEMENT), nullptr);
    // the file that the editor does not hold is read from the disk
    EXPECT_NE(loaded.def("leaf", SPICE_DEF_SUBCKT), SPICE_NONE);
}

TEST(EditorDocument, DocumentThatCannotBeRead) {
    const TempFolder files;
    const Loaded loaded(files.file("nothing.sp"));

    ASSERT_NE(loaded.document, nullptr);
    ASSERT_EQ(loaded.tables->file_count, 1u);
    EXPECT_EQ(loaded.file(0).text.size, 0u);
    ASSERT_EQ(loaded.tables->fault_count, 1u);
    EXPECT_FALSE(loaded.tables->faults[0].warning);
}

TEST(EditorCommand, ShortForms) {
    EXPECT_EQ(view(spice_canonical_command(arg("inc"))), "include");
    EXPECT_EQ(view(spice_canonical_command(arg("sub"))), "subckt");
    EXPECT_EQ(view(spice_canonical_command(arg("lib"))), "lib");
    const string other = "bogus";
    EXPECT_EQ(spice_canonical_command(arg(other)).text, other.data());
}
