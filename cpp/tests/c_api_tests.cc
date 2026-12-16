// Tests of the C header of the query engine (spice/query.h): a load and
// its errors, the texts that a caller gives in place of files, the page
// and the arguments that can be left out, and the JSON of an error.
//
// Every answer of the engine goes through this header in answers.py (the
// tool `spice_query` asks through it).
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

#include "check.h"
#include "spice/query.h"

namespace {

namespace fs = std::filesystem;
using std::string;
using std::string_view;

spice_str arg(string_view text) { return {text.data(), text.size()}; }

// The text `json` that the engine gave, which is freed
string taken(char* json) {
    string text = json == nullptr ? "" : json;
    spice_free_text(json);
    return text;
}

bool holds(const string& json, string_view part) { return json.find(part) != string::npos; }

// A folder of the test `name`, removed with it, with the deck `main.sp`
// (which includes `sub.sp`)
struct TempDeck {
    fs::path dir;

    explicit TempDeck(const string& name)
        : dir(fs::temp_directory_path() / ("spice_c_api_tests_" + name)) {
        fs::remove_all(dir);
        fs::create_directories(dir);
        write("main.sp", "* t\n.include 'sub.sp'\nx1 a b leaf\n.end\n");
        write("sub.sp", ".subckt leaf p q\nr1 p q 1k\n.ends\n");
    }
    ~TempDeck() { fs::remove_all(dir); }

    string path(const char* file) const { return (dir / file).string(); }
    void write(const char* file, string_view text) const {
        std::ofstream(path(file), std::ios::binary) << text;
    }
};

// Loads the deck `path` with `options` (its path is set here).
spice_deck* load(const string& path, spice_load_options options, string& error) {
    options.path = arg(path);
    char* failed = nullptr;
    spice_deck* deck = spice_load(&options, &failed);
    error = taken(failed);
    return deck;
}

spice_load_options plain_options() {
    spice_load_options options{};
    options.title_line = SPICE_TITLE_AUTO;
    return options;
}

void test_a_load_and_its_queries() {
    const TempDeck files("load");
    string error;
    spice_deck* deck = load(files.path("main.sp"), plain_options(), error);
    CHECK(deck != nullptr && error.empty());

    char* json = nullptr;
    CHECK(spice_summary(deck, &json));
    CHECK(holds(taken(json), "\"definitions\":1"));
    CHECK(spice_element_info(deck, arg("x1.r1"), &json));
    CHECK(holds(taken(json), "\"kind\":\"resistor\""));

    // a page of one item, then the page after its cursor
    spice_page page{1, {}};
    CHECK(spice_net_info(deck, arg("x1"), arg("p"), arg("logical"), page, &json));
    CHECK(holds(taken(json), "\"total\":1"));
    page.cursor = arg("1");
    CHECK(spice_subckt_text(deck, arg("leaf"), page, &json));
    const string text = taken(json);
    CHECK(holds(text, "\"items\":[\"r1 p q 1k\"]") && holds(text, "\"next_cursor\":\"2\""));

    // a filter and a level that are left out, and ones that are given
    page = {50, {}};
    CHECK(spice_list_subckts(deck, {}, arg("name"), page, &json));
    CHECK(holds(taken(json), "\"total\":1"));
    CHECK(spice_list_subckts(deck, arg("zz"), arg("name"), page, &json));
    CHECK(holds(taken(json), "\"total\":0"));
    CHECK(spice_diagnostics(deck, {}, page, &json));
    CHECK(holds(taken(json), "\"code\":\"title_line\""));
    CHECK(spice_diagnostics(deck, arg("error"), page, &json));
    CHECK(holds(taken(json), "\"total\":0"));
    spice_free_deck(deck);
}

void test_the_json_of_an_error() {
    const TempDeck files("errors");
    string error;
    spice_deck* deck = load(files.path("main.sp"), plain_options(), error);
    CHECK(deck != nullptr);

    char* json = nullptr;
    CHECK(!spice_subckt_info(deck, arg("lef"), {50, {}}, &json));
    const string not_found = taken(json);
    CHECK(holds(not_found, "{\"error\":{\"kind\":\"not_found\""));
    CHECK(holds(not_found, "\"suggestions\":[\"leaf\"]"));
    CHECK(holds(not_found, "\"what\":\"subckt\",\"name\":\"lef\""));

    CHECK(!spice_net_info(deck, arg(""), arg("a"), arg("sideways"), {50, {}}, &json));
    const string bad = taken(json);
    CHECK(holds(bad, "\"kind\":\"bad_argument\"") && !holds(bad, "\"what\""));
    CHECK(!spice_diagnostics(deck, arg("loud"), {50, {}}, &json));
    CHECK(holds(taken(json), "\"kind\":\"bad_argument\""));
    CHECK(!spice_subckt_text(deck, arg("leaf"), {50, arg("x")}, &json));
    CHECK(holds(taken(json), "\"kind\":\"bad_argument\""));
    spice_free_deck(deck);
}

void test_a_load_that_fails() {
    const TempDeck files("fails");
    string error;
    CHECK(load(files.path("nope.sp"), plain_options(), error) == nullptr);
    CHECK(holds(error, "{\"error\":{\"kind\":\"io\"") && holds(error, "nope.sp"));

    spice_load_options options = plain_options();
    options.top = arg("nothing");
    CHECK(load(files.path("main.sp"), options, error) == nullptr);
    CHECK(holds(error, "\"kind\":\"no_top_level\""));

    options.top = arg("leaf");
    spice_deck* deck = load(files.path("main.sp"), options, error);
    CHECK(deck != nullptr);
    char* json = nullptr;
    CHECK(spice_summary(deck, &json));
    CHECK(holds(taken(json), "\"root\":\"subckt:leaf\""));
    spice_free_deck(deck);
}

// What `supply_sub` gives in place of `sub.sp`
struct Texts {
    string sub; // the text; empty: the file cannot be read
    int asked = 0;
};

// A `spice_supply`: the text of `sub.sp` from the `Texts` of `context`.
bool supply_sub(void* context, spice_str path, spice_supplied* supplied) {
    const string_view name(path.text, path.size);
    if (name.size() < 6 || name.substr(name.size() - 6) != "sub.sp") return false;
    Texts& texts = *static_cast<Texts*>(context);
    ++texts.asked;
    if (texts.sub.empty()) {
        spice_supplied_error(supplied, arg("the editor lost it"));
    } else {
        const std::uint32_t lone_cr[] = {2};
        spice_supplied_text(supplied, arg(texts.sub), 0, lone_cr, 1);
    }
    return true;
}

void test_texts_in_place_of_files() {
    const TempDeck files("texts");
    Texts texts;
    texts.sub = ".subckt leaf p q\nr1 p q 1k\nr2 p q 2k\n.ends\n";
    spice_load_options options = plain_options();
    options.supply = supply_sub;
    options.supply_context = &texts;
    string error;
    spice_deck* deck = load(files.path("main.sp"), options, error);
    CHECK(deck != nullptr && texts.asked == 1);
    char* json = nullptr;
    // the element of the text, which the file does not have
    CHECK(spice_element_info(deck, arg("x1.r2"), &json));
    taken(json);
    // the lone CR that the caller reported is a diagnostic of the deck
    CHECK(spice_diagnostics(deck, {}, {50, {}}, &json));
    CHECK(holds(taken(json), "sub.sp"));
    spice_free_deck(deck);

    texts.sub.clear();
    deck = load(files.path("main.sp"), options, error);
    CHECK(deck != nullptr);
    CHECK(spice_diagnostics(deck, arg("error"), {50, {}}, &json));
    CHECK(holds(taken(json), "the editor lost it"));
    spice_free_deck(deck);
}

} // namespace

int main() {
    test_a_load_and_its_queries();
    test_the_json_of_an_error();
    test_a_load_that_fails();
    test_texts_in_place_of_files();
    return test_result("c api tests");
}
