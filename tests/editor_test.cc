// What an editor reads of a parse (editor/document.h): the levels and the
// definitions of a document, the words of its files, its outline and its
// diagnostics, `.lib` sections parsed for themselves, and supplied texts.
#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "editor/document.h"
#include "editor/places.h"
#include "language/deck.h"
#include "spice/text.h"
#include "temp_folder.h"
#include "text/command_names.h"

using std::string;
using std::string_view;
using namespace spice::editor;

namespace {

// A loaded document
struct Loaded {
    std::unique_ptr<spice::language::LanguageDeck> deck;
    const Document& tables;

    explicit Loaded(const string& path, spice::SupplyText supply = nullptr)
        : deck(spice::language::LanguageDeck::load({path, std::move(supply), nullptr})),
          tables(deck->document()) {}

    const File& file(std::size_t number) const { return tables.files[number]; }
    string_view text(std::uint32_t file, std::size_t start, std::size_t len) const {
        return tables.files[file].text.substr(start, len);
    }
    string_view text(std::uint32_t file, ByteSpan span) const {
        return text(file, span.start, span.len);
    }
    string_view name(const NameDef& def) const { return text(def.file, def.name); }

    // The first site of file `file` whose word is `word` and whose kind is
    // `kind`, or null
    const Site* site(std::uint32_t file, string_view word, SiteKind kind) const {
        for (const Site& site : tables.files[file].sites) {
            if (site.kind() == kind && text(file, site.start, site.len) == word) return &site;
        }
        return nullptr;
    }

    // The number of the first definition named `name` of kind `kind`, or
    // kNone
    std::uint32_t def(string_view name, DefKind kind) const {
        for (std::uint32_t d = 0; d < tables.defs.size(); ++d) {
            const NameDef& def = tables.defs[d];
            if (def.kind == kind && this->name(def) == name) return d;
        }
        return kNone;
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
    if (loaded.tables.faults.empty()) return {};
    const Fault& fault = loaded.tables.faults[0];
    return string(loaded.text(0, fault.start, fault.end - fault.start));
}

// Gives the text `text` of `main.sp` that an editor holds, and no other file.
spice::SupplyText supply_main(const string& text) {
    return [&text](const string& path, spice::SuppliedText& supplied) {
        if (path.size() < 7 || path.substr(path.size() - 7) != "main.sp") return false;
        supplied.text = spice::decode_text(text);
        return true;
    };
}

} // namespace

TEST(EditorDocument, FilesOfADocument) {
    const TempFolder files;
    const Loaded loaded(write_deck(files));
    const Document& tables = loaded.tables;

    // the document, the file that it includes, and last the file that
    // cannot be read: it has no text, and no level reads it
    ASSERT_EQ(tables.files.size(), 3u);
    EXPECT_EQ(loaded.file(0).path, files.file("main.sp"));
    EXPECT_EQ(loaded.file(0).text, kDeck);
    EXPECT_TRUE(loaded.file(0).section.empty());
    EXPECT_TRUE(loaded.file(0).has_title);
    EXPECT_EQ(loaded.text(0, loaded.file(0).title), "* title");
    EXPECT_EQ(loaded.file(1).path, files.file("sub.sp"));
    EXPECT_FALSE(loaded.file(1).has_title);
    EXPECT_EQ(loaded.file(1).base_line, 0u);
    EXPECT_EQ(loaded.file(2).path, files.file("gone.sp"));
    EXPECT_EQ(loaded.file(2).text.size(), 0u);
    EXPECT_EQ(loaded.file(2).level, kNone);

    // an include line knows its file
    ASSERT_EQ(loaded.file(0).includes.size(), 2u);
    EXPECT_EQ(loaded.file(0).includes[0].line, 13u);
    EXPECT_EQ(loaded.file(0).includes[0].target, 1u);
    EXPECT_EQ(loaded.file(0).includes[1].line, 14u);
    EXPECT_EQ(loaded.file(0).includes[1].target, kNone);
}

TEST(EditorDocument, LevelsAndDefinitions) {
    const TempFolder files;
    const Loaded loaded(write_deck(files));
    const Document& tables = loaded.tables;

    // a subckt: its body is a level inside the level that holds it, and
    // its ports are the definitions right after it
    const std::uint32_t inv = loaded.def("inv", DefKind::Subckt);
    ASSERT_NE(inv, kNone);
    const NameDef& subckt = tables.defs[inv];
    EXPECT_EQ(subckt.level, loaded.file(0).level);
    ASSERT_NE(subckt.subckt, nullptr);
    EXPECT_EQ(subckt.subckt->def->ports.size(), 4u);
    EXPECT_EQ(tables.levels[subckt.level].parent, kNone);
    const std::uint32_t body_level = loaded.file(0).extents[0].level;
    EXPECT_EQ(tables.levels[body_level].parent, subckt.level);
    EXPECT_EQ(tables.levels[body_level].subckt, subckt.subckt);
    const string_view body = loaded.text(0, span_of(subckt.subckt->def->text));
    EXPECT_EQ(body.substr(0, 11), ".subckt inv");
    EXPECT_EQ(body.substr(body.size() - 6), ".ends\n");
    const char* const ports[] = {"a", "y", "vdd", "vss"};
    for (std::uint32_t p = 0; p < 4; ++p) {
        const NameDef& port = tables.defs[inv + 1 + p];
        EXPECT_EQ(port.kind, DefKind::Port);
        EXPECT_EQ(loaded.name(port), ports[p]);
        EXPECT_EQ(port.level, body_level);
    }
    // a parameter of the `.subckt` line and one of the body are of the body
    EXPECT_EQ(tables.defs[loaded.def("wn", DefKind::Param)].level, body_level);
    EXPECT_EQ(tables.defs[loaded.def("half", DefKind::Param)].level, body_level);
    EXPECT_EQ(tables.defs[loaded.def("nch", DefKind::Model)].level, subckt.level);
    EXPECT_EQ(tables.defs[loaded.def("f", DefKind::Func)].level, subckt.level);

    // the body is an extent of its file
    ASSERT_EQ(loaded.file(0).extents.size(), 2u);
    EXPECT_EQ(loaded.file(0).extents[0].start, subckt.subckt->def->text.start);

    // an included file is read into the level of its include line
    const NameDef& leaf = tables.defs[loaded.def("leaf", DefKind::Subckt)];
    EXPECT_EQ(leaf.file, 1u);
    EXPECT_EQ(leaf.level, subckt.level);
    EXPECT_EQ(loaded.file(1).level, subckt.level);

    // the statements after `.alter` are a level of their own, to the end
    // of the file
    const NameDef& altered = tables.defs.back();
    EXPECT_EQ(loaded.name(altered), "vdd");
    EXPECT_NE(altered.level, subckt.level);
    EXPECT_EQ(tables.levels[altered.level].parent, subckt.level);
    EXPECT_EQ(tables.levels[altered.level].subckt, nullptr);
    EXPECT_EQ(loaded.file(0).extents[1].level, altered.level);
    EXPECT_EQ(loaded.file(0).extents[1].end, loaded.file(0).text.size());

    // a function, whose arguments are words of its file
    ASSERT_EQ(tables.functions.size(), 1u);
    EXPECT_EQ(tables.functions[0]->args.size(), 2u);
    EXPECT_NE(loaded.site(0, "x", SiteKind::Function), nullptr);
}

TEST(EditorDocument, WordsOfAFile) {
    const TempFolder files;
    const Loaded loaded(write_deck(files));
    const File& file = loaded.file(0);
    const std::uint32_t body = file.extents[0].level;

    // the sites are in the order of the text
    for (std::size_t s = 1; s < file.sites.size(); ++s) {
        EXPECT_LE(file.sites[s - 1].start, file.sites[s].start);
    }

    // an `X` line: its name, its pins with their numbers, its subckt, its key
    EXPECT_NE(loaded.site(0, "x1", SiteKind::Element), nullptr);
    const Site* callee = loaded.site(0, "inv", SiteKind::Callee);
    const Site* first = loaded.site(0, "in", SiteKind::Pin);
    const Site* last = loaded.site(0, "0", SiteKind::Pin);
    const Site* key = loaded.site(0, "wn", SiteKind::Key);
    ASSERT_NE(callee, nullptr);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(last, nullptr);
    ASSERT_NE(key, nullptr);
    EXPECT_EQ(first->pin(), 0u);
    EXPECT_EQ(last->pin(), 3u);
    EXPECT_EQ(first->level, file.level);
    // the pins, the subckt name and the key share the statement of their line
    EXPECT_EQ(first->of, last->of);
    EXPECT_EQ(first->of, callee->of);
    EXPECT_EQ(first->of, key->of);
    const spice::ElementLine& x_line = *file.elements[first->of];
    EXPECT_EQ(x_line.name(), "x1");
    EXPECT_EQ(x_line.text(x_line.subckt_call().subckt), "inv");

    // a device: its nodes, its model, a key of a `+` line, a value
    const Site* node = loaded.site(0, "y", SiteKind::Node);
    ASSERT_NE(node, nullptr);
    EXPECT_EQ(node->level, body);
    EXPECT_NE(loaded.site(0, "nch", SiteKind::Model), nullptr);
    const Site* length = loaded.site(0, "l", SiteKind::Key);
    ASSERT_NE(length, nullptr);
    EXPECT_EQ(file.elements[length->of]->name(), "mn");
    EXPECT_NE(loaded.site(0, "wn", SiteKind::Expr), nullptr);
    EXPECT_NE(loaded.site(0, "wn/2", SiteKind::Expr), nullptr);
    // the value of an R, C or L line can be the name of a model
    EXPECT_NE(loaded.site(0, "rmod", SiteKind::ModelOrValue), nullptr);
    EXPECT_NE(loaded.site(0, "2*half", SiteKind::ModelOrValue), nullptr);
    // a card, and a function with its number
    EXPECT_NE(loaded.site(0, "vth0", SiteKind::CardKey), nullptr);
    const Site* function = loaded.site(0, "x+y", SiteKind::Function);
    ASSERT_NE(function, nullptr);
    EXPECT_EQ(function->of, 0u);

    // the values that an editor can evaluate, in the order of their ends
    ASSERT_EQ(file.values.size(), 4u);
    const std::vector<ValueSite>& values = file.values;
    EXPECT_TRUE(values[0].param);
    EXPECT_EQ(loaded.text(0, values[0].owner.start, values[0].owner.len), "half");
    EXPECT_FALSE(values[1].param);
    EXPECT_EQ(loaded.text(0, values[1].owner.start, values[1].owner.len), "mn");
    EXPECT_EQ(loaded.text(0, values[2].owner.start, values[2].owner.len), "r1");
    EXPECT_EQ(loaded.text(0, values[3].end() - 8, 8), "'2*half'");
}

TEST(EditorDocument, ATransmissionLine) {
    const TempFolder files;
    const string deck = "* other\nt1 in 0 out 0 z0=50 td=1n\n";
    const Loaded loaded(files.write("main.sp", deck).string());
    EXPECT_NE(loaded.site(0, "t1", SiteKind::Element), nullptr);
    EXPECT_NE(loaded.site(0, "out", SiteKind::Node), nullptr);
    EXPECT_NE(loaded.site(0, "td", SiteKind::Key), nullptr);
    // the line names no model
    EXPECT_EQ(loaded.site(0, "", SiteKind::Model), nullptr);
    ASSERT_EQ(loaded.tables.outline.size(), 1u);
    EXPECT_EQ(loaded.tables.outline[0].kind, SymbolKind::Device);
    EXPECT_EQ(loaded.tables.outline[0].name, "t1");
}

// A file that is included twice makes a run of its `.alter` line each time: the
// text after the `.alter` line of the deck is of the third run.
TEST(EditorDocument, AnAlterLineOfAFileThatIsIncludedTwice) {
    TempFolder folder;
    folder.write("run.inc", ".param x=1\n.alter\n.param y=2\n");
    Loaded loaded(folder.write("deck.sp", "* title\n.include 'run.inc'\n.include 'run.inc'\n"
                                          ".alter\n.param z=3\n"));
    const NameDef& z = loaded.tables.defs[loaded.def("z", DefKind::Param)];
    ASSERT_EQ(loaded.file(0).extents.size(), 1u);
    EXPECT_EQ(loaded.file(0).extents[0].level, z.level);
    EXPECT_EQ(loaded.file(1).extents.size(), 2u);
}

TEST(EditorDocument, WordsAroundSubcktsAreInTextOrder) {
    // The levels are read one after the other: the lines of the top level
    // after a subckt come before its body in the walk.
    const TempFolder files;
    const Loaded loaded(files
                            .write("main.sp", "* order\nr1 a b ra\n.param ra=1\n"
                                              ".subckt c p q\nr2 p q rb\n.param rb=2\n.ends\n"
                                              "r3 a 0 ra\nx1 a b c\n"
                                              ".subckt d p\nr4 p 0 1\n.ends\nr5 b 0 rb\n.end\n")
                            .string());
    const File& file = loaded.file(0);
    ASSERT_GT(file.sites.size(), 10u);
    for (std::size_t s = 1; s < file.sites.size(); ++s) {
        EXPECT_LE(file.sites[s - 1].start, file.sites[s].start);
    }
    ASSERT_GE(file.values.size(), 4u);
    for (std::size_t v = 1; v < file.values.size(); ++v) {
        EXPECT_LE(file.values[v - 1].end(), file.values[v].end());
    }
    EXPECT_EQ(loaded.site(0, "r5", SiteKind::Element)->level, file.level);
}

TEST(EditorDocument, Outline) {
    const TempFolder files;
    const Loaded loaded(write_deck(files));
    const Document& tables = loaded.tables;

    // the subckt with what it holds, then the others in the order of the
    // text; an included file has no entry
    struct Entry {
        std::uint32_t parent;
        SymbolKind kind;
        const char* name;
        const char* detail;
    };
    const std::uint32_t top = kNone;
    const Entry expected[] = {
        {top, SymbolKind::Subckt, "inv", "a y vdd vss"},
        {0, SymbolKind::Param, "half", "param"},
        {0, SymbolKind::Device, "mn", "nch"},
        {0, SymbolKind::Device, "r1", "rmod"},
        {0, SymbolKind::Device, "c1", "2*half"},
        {top, SymbolKind::Param, "vdd", "param"},
        {top, SymbolKind::Model, "nch", "model"},
        {top, SymbolKind::Func, "f", "function"},
        {top, SymbolKind::Instance, "x1", "inv"},
        {top, SymbolKind::Param, "vdd", "param"},
    };
    const std::size_t count = sizeof(expected) / sizeof(expected[0]);
    ASSERT_EQ(tables.outline.size(), count);
    for (std::size_t s = 0; s < count; ++s) {
        SCOPED_TRACE(expected[s].name);
        const OutlineEntry& symbol = tables.outline[s];
        EXPECT_EQ(symbol.file, 0u);
        EXPECT_EQ(symbol.parent, expected[s].parent);
        EXPECT_EQ(symbol.kind, expected[s].kind);
        EXPECT_EQ(symbol.name, expected[s].name);
        EXPECT_EQ(symbol.detail, expected[s].detail);
        EXPECT_EQ(loaded.text(0, symbol.selection), expected[s].name);
    }
    // the text of a subckt is its whole body, to the end of its `.ends` line
    const spice::SubcktDef& inv = *tables.defs[loaded.def("inv", DefKind::Subckt)].subckt;
    EXPECT_EQ(loaded.text(0, tables.outline[0].range), loaded.text(0, span_of(inv.def->text)));
    // the text of an element has its `+` lines; that of a parameter is its line
    EXPECT_EQ(loaded.text(0, tables.outline[2].range), "mn y a vss vss nch w=wn\n+ l=0.1u");
    EXPECT_EQ(loaded.text(0, tables.outline[1].range), ".param half='wn/2'");
    const ByteSpan mn = tables.outline[2].range;
    TextPlace end = place_of(loaded.file(0), mn.start + mn.len);
    EXPECT_EQ(end.line, 7u);
    EXPECT_EQ(end.column, 8u);
}

TEST(EditorDocument, LongOutlineCountsWhatItLeavesOut) {
    const TempFolder files;
    string text = "* many\n.subckt cell a b\nr0 a b 1\n.ends\n";
    const std::size_t elements = 20010;
    for (std::size_t r = 1; r <= elements; ++r) text += "r" + std::to_string(r) + " a b 1\n";
    const Loaded loaded(files.write("main.sp", text).string());
    const Document& tables = loaded.tables;

    // the subckt, the element inside it, 19999 elements, and one entry
    // for the 11 that are left out
    ASSERT_EQ(tables.outline.size(), 2u + 19999 + 1);
    const OutlineEntry& more = tables.outline.back();
    EXPECT_EQ(more.kind, SymbolKind::More);
    EXPECT_EQ(more.name, "\xE2\x80\xA6 11 more");
    EXPECT_EQ(more.parent, kNone);
    EXPECT_EQ(loaded.text(0, more.selection), "r20010");
}

TEST(EditorDocument, Diagnostics) {
    const TempFolder files;
    const Loaded loaded(write_deck(files));
    const Document& tables = loaded.tables;

    // in the order of the text: the include line whose file is not there,
    // then the command that the parser does not know, with its word
    ASSERT_EQ(tables.faults.size(), 2u);
    const Fault& missing = tables.faults[0];
    EXPECT_EQ(missing.file, 0u);
    EXPECT_FALSE(missing.warning);
    EXPECT_EQ(missing.start, string_view(kDeck).find("\nx1 in"));
    const Fault& unknown = tables.faults[1];
    EXPECT_TRUE(unknown.warning);
    EXPECT_EQ(loaded.text(0, unknown.start, unknown.end - unknown.start), ".bogus");
    EXPECT_EQ(unknown.message, "unknown command `.bogus`: it is kept as written");
}

TEST(EditorDocument, WrongLineMarksWhereItIsWrong) {
    const TempFolder files;

    // a word that is missing at the end of the line marks the line
    EXPECT_EQ(marked(files, "r1 a"), "r1 a");
    EXPECT_EQ(marked(files, ".model m"), ".model m");
    EXPECT_EQ(marked(files, ".data d"), ".data d");
    EXPECT_EQ(marked(files, "mn"), "mn");
    // a character that cannot stand there marks itself
    EXPECT_EQ(marked(files, "r2 a { b"), "{");
    // a line that is no element marks the line
    EXPECT_EQ(marked(files, "1x a b"), "1x a b");
    // a second coupling marks the place after the name
    EXPECT_EQ(marked(files, "k1 a b '1' '2'"), "a");
}

TEST(EditorDocument, FileWithManyDiagnostics) {
    const TempFolder files;
    string text = "* many\n";
    for (std::size_t line = 0; line < 5003; ++line) text += ".bogus\n";
    const Loaded loaded(files.write("main.sp", text).string());
    const Document& tables = loaded.tables;

    // the first 5000, and one more that counts the rest
    ASSERT_EQ(tables.faults.size(), 5001u);
    const Fault& rest = tables.faults.back();
    EXPECT_TRUE(rest.warning);
    EXPECT_EQ(rest.start, 0u);
    EXPECT_EQ(rest.end, 0u);
    EXPECT_EQ(rest.message, "3 more problems of this file are not listed");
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
    const Document& tables = loaded.tables;

    // the whole file, then each section that it defines with what it
    // includes; a section that is read twice is one file
    ASSERT_EQ(tables.files.size(), 3u);
    EXPECT_TRUE(loaded.file(0).section.empty());
    EXPECT_FALSE(loaded.file(0).has_title);
    // (the text of a section starts at the end of its `.lib` line)
    EXPECT_EQ(loaded.file(1).section, "tt");
    EXPECT_EQ(loaded.file(1).base_line, 0u);
    EXPECT_EQ(loaded.file(1).text.substr(0, 16), "\n.param corner=1");
    EXPECT_EQ(loaded.file(2).section, "core");
    EXPECT_EQ(loaded.file(2).base_line, 4u);
    // `core` is read by `tt` first: into its level
    EXPECT_EQ(loaded.file(2).level, loaded.file(1).level);
    EXPECT_NE(loaded.file(1).level, loaded.file(0).level);
    ASSERT_EQ(loaded.file(1).includes.size(), 1u);
    EXPECT_EQ(loaded.file(1).includes[0].target, 2u);

    // each section is an entry with its outline, in the order of the files
    ASSERT_EQ(tables.outline.size(), 4u);
    const std::vector<OutlineEntry>& symbols = tables.outline;
    EXPECT_EQ(symbols[0].kind, SymbolKind::Section);
    EXPECT_EQ(symbols[0].name, "lib tt");
    EXPECT_EQ(symbols[0].file, 1u);
    EXPECT_EQ(loaded.text(1, symbols[0].range), loaded.file(1).text);
    EXPECT_EQ(symbols[1].name, "corner");
    EXPECT_EQ(symbols[1].parent, 0u);
    EXPECT_EQ(symbols[2].name, "lib core");
    EXPECT_EQ(symbols[2].parent, kNone);
    EXPECT_EQ(symbols[3].name, "nch");
    EXPECT_EQ(symbols[3].file, 2u);
    EXPECT_EQ(symbols[3].parent, 2u);
    EXPECT_EQ(tables.faults.size(), 0u);
}

TEST(EditorDocument, TextOfAnEditorInPlaceOfAFile) {
    const TempFolder files;
    string edited = "* edited\n.include 'sub.sp'\nx9 a b leaf\n";
    const Loaded loaded(write_deck(files), supply_main(edited));

    ASSERT_EQ(loaded.tables.files.size(), 2u);
    EXPECT_EQ(loaded.file(0).text, edited);
    EXPECT_NE(loaded.site(0, "x9", SiteKind::Element), nullptr);
    // the file that the editor does not hold is read from the disk
    EXPECT_NE(loaded.def("leaf", DefKind::Subckt), kNone);
}

TEST(EditorDocument, DocumentThatCannotBeRead) {
    const TempFolder files;
    const Loaded loaded(files.file("nothing.sp"));

    ASSERT_NE(loaded.deck, nullptr);
    ASSERT_EQ(loaded.tables.files.size(), 1u);
    EXPECT_EQ(loaded.file(0).text.size(), 0u);
    ASSERT_EQ(loaded.tables.faults.size(), 1u);
    EXPECT_FALSE(loaded.tables.faults[0].warning);
}

TEST(EditorCommand, ShortForms) {
    EXPECT_EQ(spice::canonical_command(string_view("inc")), "include");
    EXPECT_EQ(spice::canonical_command(string_view("sub")), "subckt");
    EXPECT_EQ(spice::canonical_command(string_view("lib")), "lib");
    const string other = "bogus";
    EXPECT_EQ(spice::canonical_command(other).data(), other.data());
}
