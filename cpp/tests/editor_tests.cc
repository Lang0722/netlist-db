// Tests of what an editor reads of a parse (spice/editor.h): the levels
// and the definitions of a document, the words of its files, its outline
// and its diagnostics, the `.lib` sections that are parsed for
// themselves, and the texts that an editor gives in place of files.
//
// The language server reads these tables (`lsp/`); its own tests ask
// whole questions of them.
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include "check.h"
#include "spice/editor.h"

namespace {

namespace fs = std::filesystem;
using std::string;
using std::string_view;

spice_str arg(string_view text) { return {text.data(), text.size()}; }
string_view view(spice_str text) { return {text.text, text.size}; }

// A folder of the test `name`, removed with it
struct TempDir {
    fs::path dir;

    explicit TempDir(const string& name)
        : dir(fs::temp_directory_path() / ("spice_editor_tests_" + name)) {
        fs::remove_all(dir);
        fs::create_directories(dir);
    }
    ~TempDir() { fs::remove_all(dir); }

    string path(const char* file) const { return (dir / file).string(); }
    void write(const char* file, string_view text) const {
        std::ofstream(path(file), std::ios::binary) << text;
    }
};

// A loaded document, freed with it
struct Loaded {
    spice_document* document = nullptr;
    const spice_document_view* tables = nullptr;

    explicit Loaded(const string& path, const std::vector<string>& sections = {},
                    spice_supply supply = nullptr, void* context = nullptr) {
        std::vector<spice_str> names;
        for (const string& section : sections) names.push_back(arg(section));
        spice_document_options options{};
        options.path = arg(path);
        options.sections = names.data();
        options.section_count = names.size();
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

// The folder of the test `name` with the deck `main.sp`, which includes
// `sub.sp` and a file that is not there
TempDir deck_files(const string& name) {
    TempDir files(name);
    files.write("main.sp", kDeck);
    files.write("sub.sp", ".subckt leaf p q\nr1 p q 1k\n.ends\n");
    return files;
}

void test_the_files_of_a_document() {
    const TempDir files = deck_files("files");
    const Loaded loaded(files.path("main.sp"));
    const spice_document_view& tables = *loaded.tables;

    // the document, the file that it includes, and last the file that
    // cannot be read: it has no text, and no level reads it
    CHECK(tables.file_count == 3);
    CHECK(view(loaded.file(0).path) == files.path("main.sp"));
    CHECK(view(loaded.file(0).text) == kDeck);
    CHECK(loaded.file(0).section.text == nullptr);
    CHECK(loaded.file(0).has_title && loaded.text(0, loaded.file(0).title) == "* title");
    CHECK(view(loaded.file(1).path) == files.path("sub.sp"));
    CHECK(!loaded.file(1).has_title && loaded.file(1).base_line == 0);
    CHECK(view(loaded.file(2).path) == files.path("gone.sp"));
    CHECK(loaded.file(2).text.size == 0 && loaded.file(2).level == SPICE_NONE);

    // an include line knows its file
    CHECK(loaded.file(0).include_count == 2);
    CHECK(loaded.file(0).includes[0].line == 13 && loaded.file(0).includes[0].target == 1);
    CHECK(loaded.file(0).includes[1].line == 14);
    CHECK(loaded.file(0).includes[1].target == SPICE_NONE);
}

void test_levels_and_definitions() {
    const TempDir files = deck_files("names");
    const Loaded loaded(files.path("main.sp"));
    const spice_document_view& tables = *loaded.tables;

    // a subckt: its body is a level inside the level that holds it, and
    // its ports are the definitions right after it
    const std::uint32_t inv = loaded.def("inv", SPICE_DEF_SUBCKT);
    CHECK(inv != SPICE_NONE);
    const spice_def& subckt = tables.defs[inv];
    CHECK(subckt.level == loaded.file(0).level && subckt.ports == 4);
    CHECK(tables.levels[subckt.level].parent == SPICE_NONE);
    CHECK(tables.levels[subckt.body].parent == subckt.level);
    CHECK(tables.levels[subckt.body].owner == inv);
    const string_view body = loaded.text(0, subckt.text);
    CHECK(body.substr(0, 11) == ".subckt inv" && body.substr(body.size() - 6) == ".ends\n");
    const char* const ports[] = {"a", "y", "vdd", "vss"};
    for (std::uint32_t p = 0; p < 4; ++p) {
        const spice_def& port = tables.defs[inv + 1 + p];
        CHECK(port.kind == SPICE_DEF_PORT && loaded.name(port) == ports[p]);
        CHECK(port.level == subckt.body);
    }
    // a parameter of the `.subckt` line and one of the body are of the body
    CHECK(tables.defs[loaded.def("wn", SPICE_DEF_PARAM)].level == subckt.body);
    CHECK(tables.defs[loaded.def("half", SPICE_DEF_PARAM)].level == subckt.body);
    CHECK(tables.defs[loaded.def("nch", SPICE_DEF_MODEL)].level == subckt.level);
    CHECK(tables.defs[loaded.def("f", SPICE_DEF_FUNC)].level == subckt.level);

    // the body is an extent of its file
    CHECK(loaded.file(0).extent_count == 2);
    CHECK(loaded.file(0).extents[0].start == subckt.text.start);
    CHECK(loaded.file(0).extents[0].level == subckt.body);

    // an included file is read into the level of its include line
    const spice_def& leaf = tables.defs[loaded.def("leaf", SPICE_DEF_SUBCKT)];
    CHECK(leaf.file == 1 && leaf.level == subckt.level);
    CHECK(loaded.file(1).level == subckt.level);

    // the statements after `.alter` are a level of their own, to the end
    // of the file
    const spice_def& altered = tables.defs[tables.def_count - 1];
    CHECK(loaded.name(altered) == "vdd" && altered.level != subckt.level);
    CHECK(tables.levels[altered.level].parent == subckt.level);
    CHECK(tables.levels[altered.level].owner == SPICE_NONE);
    CHECK(loaded.file(0).extents[1].level == altered.level);
    CHECK(loaded.file(0).extents[1].end == loaded.file(0).text.size);

    // the names of `.global`, and the arguments of a function
    CHECK(tables.global_count == 1);
    CHECK(loaded.text(0, tables.globals[0].start, tables.globals[0].len) == "vdd");
    CHECK(tables.function_count == 1 && tables.functions[1] - tables.functions[0] == 2);
    CHECK(loaded.text(0, tables.arguments[0]) == "x" && loaded.text(0, tables.arguments[1]) == "y");
}

void test_the_words_of_a_file() {
    const TempDir files = deck_files("sites");
    const Loaded loaded(files.path("main.sp"));
    const spice_document_file& file = loaded.file(0);
    const std::uint32_t body = loaded.tables->defs[loaded.def("inv", SPICE_DEF_SUBCKT)].body;

    // the sites are in the order of the text
    for (std::size_t s = 1; s < file.site_count; ++s) {
        CHECK(file.sites[s - 1].start <= file.sites[s].start);
    }

    // an `X` line: its name, its pins with their numbers, its subckt, its key
    CHECK(loaded.site(0, "x1", SPICE_SITE_ELEMENT) != nullptr);
    const spice_site* callee = loaded.site(0, "inv", SPICE_SITE_CALLEE);
    const spice_site* first = loaded.site(0, "in", SPICE_SITE_PIN);
    const spice_site* last = loaded.site(0, "0", SPICE_SITE_PIN);
    const spice_site* key = loaded.site(0, "wn", SPICE_SITE_KEY);
    CHECK(callee != nullptr && first != nullptr && last != nullptr && key != nullptr);
    if (callee != nullptr && first != nullptr && last != nullptr && key != nullptr) {
        CHECK((first->kind_and_pin >> 8) == 0 && (last->kind_and_pin >> 8) == 3);
        CHECK(first->level == file.level);
        // the pins, the subckt name and the key share the statement of
        // their line
        CHECK(first->of == last->of && first->of == callee->of && first->of == key->of);
        const spice_statement& line = file.statements[first->of];
        CHECK(loaded.text(0, line.element_start, line.element_len) == "x1");
        CHECK(loaded.text(0, line.callee_start, line.callee_len) == "inv");
    }

    // a device: its nodes, its model, a key of a `+` line, a value
    const spice_site* node = loaded.site(0, "y", SPICE_SITE_NODE);
    CHECK(node != nullptr && node->level == body);
    CHECK(loaded.site(0, "nch", SPICE_SITE_MODEL) != nullptr);
    const spice_site* length = loaded.site(0, "l", SPICE_SITE_KEY);
    CHECK(length != nullptr);
    if (length != nullptr) {
        const spice_statement& line = file.statements[length->of];
        CHECK(loaded.text(0, line.element_start, line.element_len) == "mn");
        CHECK(line.callee_len == 0);
    }
    CHECK(loaded.site(0, "wn", SPICE_SITE_EXPR) != nullptr);
    CHECK(loaded.site(0, "wn/2", SPICE_SITE_EXPR) != nullptr);
    // the value of an R, C or L line can be the name of a model
    CHECK(loaded.site(0, "rmod", SPICE_SITE_MODEL_OR_VALUE) != nullptr);
    CHECK(loaded.site(0, "2*half", SPICE_SITE_MODEL_OR_VALUE) != nullptr);
    // a card, and a function with its number
    CHECK(loaded.site(0, "vth0", SPICE_SITE_CARD_KEY) != nullptr);
    const spice_site* function = loaded.site(0, "x+y", SPICE_SITE_FUNCTION);
    CHECK(function != nullptr && function->of == 0);

    // the values that an editor can evaluate, in the order of their ends
    CHECK(file.value_count == 4);
    const spice_value_site* values = file.values;
    CHECK(values[0].owner_kind == SPICE_VALUE_PARAM);
    CHECK(loaded.text(0, values[0].owner_start, values[0].owner_len) == "half");
    CHECK(values[1].owner_kind == SPICE_VALUE_ELEMENT_KEY);
    CHECK(loaded.text(0, values[1].owner_start, values[1].owner_len) == "mn");
    CHECK(loaded.text(0, values[1].key_start, values[1].key_len) == "w");
    CHECK(values[2].owner_kind == SPICE_VALUE_ELEMENT);
    CHECK(loaded.text(0, values[2].owner_start, values[2].owner_len) == "r1");
    CHECK(loaded.text(0, values[3].end - 8, 8) == "'2*half'");
}

void test_the_outline() {
    const TempDir files = deck_files("outline");
    const Loaded loaded(files.path("main.sp"));
    const spice_document_view& tables = *loaded.tables;

    // the subckt with what it holds, then the others in the order of the
    // text; an included file has no entry
    struct Entry {
        std::uint32_t depth;
        spice_symbol_kind kind;
        const char* name;
        const char* detail;
    };
    const Entry expected[] = {
        {0, SPICE_SYMBOL_SUBCKT, "inv", ""},     {1, SPICE_SYMBOL_PARAM, "half", ""},
        {1, SPICE_SYMBOL_DEVICE, "mn", "nch"},   {1, SPICE_SYMBOL_DEVICE, "r1", ""},
        {1, SPICE_SYMBOL_DEVICE, "c1", ""},      {0, SPICE_SYMBOL_PARAM, "vdd", ""},
        {0, SPICE_SYMBOL_MODEL, "nch", ""},      {0, SPICE_SYMBOL_FUNC, "f", ""},
        {0, SPICE_SYMBOL_INSTANCE, "x1", "inv"}, {0, SPICE_SYMBOL_PARAM, "vdd", ""},
    };
    const std::size_t count = sizeof(expected) / sizeof(expected[0]);
    CHECK(tables.symbol_count == count);
    for (std::size_t s = 0; s < count && s < tables.symbol_count; ++s) {
        const spice_symbol& symbol = tables.symbols[s];
        CHECK(symbol.file == 0 && symbol.depth == expected[s].depth);
        CHECK(symbol.kind == static_cast<std::uint32_t>(expected[s].kind));
        CHECK(loaded.text(0, symbol.name) == expected[s].name);
        CHECK(loaded.text(0, symbol.detail) == expected[s].detail);
    }
    // a subckt knows its definition, and its text is its whole body
    CHECK(tables.symbols[0].of == loaded.def("inv", SPICE_DEF_SUBCKT));
    CHECK(tables.symbols[0].range.start == tables.defs[tables.symbols[0].of].text.start);
    // the text of an element has its `+` lines; that of a parameter is its line
    CHECK(loaded.text(0, tables.symbols[2].range) == "mn y a vss vss nch w=wn\n+ l=0.1u");
    CHECK(loaded.text(0, tables.symbols[1].range) == ".param half='wn/2'");
}

void test_a_long_outline_counts_what_it_leaves_out() {
    const TempDir files("long_outline");
    string text = "* many\n.subckt cell a b\nr0 a b 1\n.ends\n";
    const std::size_t elements = 20010;
    for (std::size_t r = 1; r <= elements; ++r) text += "r" + std::to_string(r) + " a b 1\n";
    files.write("main.sp", text);
    const Loaded loaded(files.path("main.sp"));
    const spice_document_view& tables = *loaded.tables;

    // the subckt, the element inside it, 19999 elements, and one entry
    // for the 11 that are left out
    CHECK(tables.symbol_count == 2 + 19999 + 1);
    const spice_symbol& more = tables.symbols[tables.symbol_count - 1];
    CHECK(more.kind == SPICE_SYMBOL_MORE && more.of == 11 && more.depth == 0);
    CHECK(loaded.text(0, more.name) == "r20010");
}

void test_the_diagnostics() {
    const TempDir files = deck_files("faults");
    const Loaded loaded(files.path("main.sp"));
    const spice_document_view& tables = *loaded.tables;

    // in the order of the text: the include line whose file is not there,
    // then the command that the parser does not know, with its word
    CHECK(tables.fault_count == 2);
    const spice_fault& missing = tables.faults[0];
    CHECK(missing.file == 0 && !missing.warning);
    CHECK(missing.start == string_view(kDeck).find("\nx1 in"));
    const spice_fault& unknown = tables.faults[1];
    CHECK(unknown.warning);
    CHECK(loaded.text(0, unknown.start, unknown.end - unknown.start) == ".bogus");
    CHECK(view(unknown.message) == "unknown command `.bogus`: it is kept as written");
}

// The text that the first diagnostic of the one-line deck `line` marks
string marked(const TempDir& files, string_view line) {
    files.write("main.sp", "* wrong\n" + string(line) + "\n");
    const Loaded loaded(files.path("main.sp"));
    if (loaded.tables->fault_count == 0) return {};
    const spice_fault& fault = loaded.tables->faults[0];
    return string(loaded.text(0, fault.start, fault.end - fault.start));
}

void test_a_wrong_line_marks_where_it_is_wrong() {
    const TempDir files("marks");

    // a word that is missing at the end of the line marks the line
    CHECK(marked(files, "r1 a") == "r1 a");
    CHECK(marked(files, ".model m") == ".model m");
    CHECK(marked(files, ".data d") == ".data d");
    CHECK(marked(files, "mn") == "mn");
    // a character that cannot stand there marks itself
    CHECK(marked(files, "r2 a ; b") == ";");
    // a line that is no element marks the line
    CHECK(marked(files, "1x a b") == "1x a b");
    // an inductor that is no inductor marks its place
    CHECK(marked(files, "k1 a b") == "a");
}

void test_a_file_with_many_diagnostics() {
    const TempDir files("many_faults");
    string text = "* many\n";
    for (std::size_t line = 0; line < 5003; ++line) text += ".bogus\n";
    files.write("main.sp", text);
    const Loaded loaded(files.path("main.sp"));
    const spice_document_view& tables = *loaded.tables;

    // the first 5000, and one more that counts the rest
    CHECK(tables.fault_count == 5001);
    const spice_fault& rest = tables.faults[tables.fault_count - 1];
    CHECK(rest.warning && rest.start == 0 && rest.end == 0);
    CHECK(view(rest.message) == "3 more problems of this file are not listed");
}

void test_the_sections_of_a_library() {
    const TempDir files("sections");
    files.write("models.lib", ".lib tt\n"
                              ".param corner=1\n"
                              ".lib 'models.lib' core\n"
                              ".endl tt\n"
                              ".lib core\n"
                              ".model nch nmos level=54\n"
                              ".endl core\n");
    const Loaded loaded(files.path("models.lib"), {"tt", "core", "none"});
    const spice_document_view& tables = *loaded.tables;

    // the whole file, then each section with what it includes; a section
    // that is asked for twice is one file
    CHECK(tables.file_count == 4);
    CHECK(loaded.file(0).section.text == nullptr && !loaded.file(0).has_title);
    // (the text of a section starts at the end of its `.lib` line)
    CHECK(view(loaded.file(1).section) == "tt" && loaded.file(1).base_line == 0);
    CHECK(view(loaded.file(1).text).substr(0, 16) == "\n.param corner=1");
    CHECK(view(loaded.file(2).section) == "core" && loaded.file(2).base_line == 4);
    // `core` is read by `tt` first: into its level
    CHECK(loaded.file(2).level == loaded.file(1).level);
    CHECK(loaded.file(1).level != loaded.file(0).level);
    CHECK(loaded.file(1).include_count == 1 && loaded.file(1).includes[0].target == 2);

    // each section has its outline, in the order of the files
    CHECK(tables.symbol_count == 2);
    CHECK(tables.symbols[0].file == 1 && loaded.text(1, tables.symbols[0].name) == "corner");
    CHECK(tables.symbols[1].file == 2 && loaded.text(2, tables.symbols[1].name) == "nch");

    // a section that the file does not have is a fault of its (empty) file
    CHECK(view(loaded.file(3).section) == "none" && loaded.file(3).text.size == 0);
    CHECK(tables.fault_count == 1 && tables.faults[0].file == 3);
}

// Gives the text of `main.sp` that an editor holds, and no other file.
bool supply_main(void* context, spice_str path, spice_supplied* supplied) {
    const string_view asked = view(path);
    if (asked.size() < 7 || asked.substr(asked.size() - 7) != "main.sp") return false;
    const string& text = *static_cast<const string*>(context);
    spice_supplied_text(supplied, arg(text), 0, nullptr, 0);
    return true;
}

void test_the_text_of_an_editor_in_place_of_a_file() {
    const TempDir files = deck_files("supply");
    string edited = "* edited\n.include 'sub.sp'\nx9 a b leaf\n";
    const Loaded loaded(files.path("main.sp"), {}, supply_main, &edited);

    CHECK(loaded.tables->file_count == 2);
    CHECK(view(loaded.file(0).text) == edited);
    CHECK(loaded.site(0, "x9", SPICE_SITE_ELEMENT) != nullptr);
    // the file that the editor does not hold is read from the disk
    CHECK(loaded.def("leaf", SPICE_DEF_SUBCKT) != SPICE_NONE);
}

void test_a_document_that_cannot_be_read() {
    const TempDir files("unreadable");
    const Loaded loaded(files.path("nothing.sp"));

    CHECK(loaded.document != nullptr && loaded.tables->file_count == 1);
    CHECK(loaded.file(0).text.size == 0);
    CHECK(loaded.tables->fault_count == 1 && !loaded.tables->faults[0].warning);
}

void test_the_short_forms_of_commands() {
    CHECK(view(spice_canonical_command(arg("inc"))) == "include");
    CHECK(view(spice_canonical_command(arg("sub"))) == "subckt");
    CHECK(view(spice_canonical_command(arg("lib"))) == "lib");
    const string other = "bogus";
    CHECK(spice_canonical_command(arg(other)).text == other.data());
}

} // namespace

int main() {
    test_the_files_of_a_document();
    test_levels_and_definitions();
    test_the_words_of_a_file();
    test_the_outline();
    test_a_long_outline_counts_what_it_leaves_out();
    test_the_diagnostics();
    test_a_wrong_line_marks_where_it_is_wrong();
    test_a_file_with_many_diagnostics();
    test_the_sections_of_a_library();
    test_the_text_of_an_editor_in_place_of_a_file();
    test_a_document_that_cannot_be_read();
    test_the_short_forms_of_commands();
    return test_result("editor tests");
}
