// The C header of the query engine (spice/query.h): a load and its errors,
// the texts that a caller gives in place of files, the page and the
// arguments that can be left out, and the JSON of an error.
#include <gtest/gtest.h>

#include <string>
#include <string_view>

#include "spice/query.h"
#include "temp_folder.h"

namespace {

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

// Writes the deck `main.sp`, which includes `sub.sp`, and gives its path.
string write_deck(const TempFolder& folder) {
    folder.write("sub.sp", ".subckt leaf p q\nr1 p q 1k\n.ends\n");
    return folder.write("main.sp", "* t\n.include 'sub.sp'\nx1 a b leaf\n.end\n").string();
}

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
        spice_supplied_bytes(supplied, arg(texts.sub));
    }
    return true;
}

} // namespace

TEST(CApi, ALoadAndItsQueries) {
    TempFolder folder;
    string error;
    spice_deck* deck = load(write_deck(folder), plain_options(), error);
    ASSERT_NE(deck, nullptr);
    EXPECT_EQ(error, "");

    char* json = nullptr;
    EXPECT_TRUE(spice_summary(deck, &json));
    EXPECT_TRUE(holds(taken(json), "\"definitions\":1"));
    EXPECT_TRUE(spice_element_info(deck, arg("x1.r1"), &json));
    EXPECT_TRUE(holds(taken(json), "\"kind\":\"resistor\""));

    // a page of one item, then the page after its cursor
    spice_page page{1, {}};
    EXPECT_TRUE(spice_net_info(deck, arg("x1"), arg("p"), arg("logical"), page, &json));
    EXPECT_TRUE(holds(taken(json), "\"total\":1"));
    page.cursor = arg("1");
    EXPECT_TRUE(spice_subckt_text(deck, arg("leaf"), page, &json));
    const string text = taken(json);
    EXPECT_TRUE(holds(text, "\"items\":[\"r1 p q 1k\"]"));
    EXPECT_TRUE(holds(text, "\"next_cursor\":\"2\""));

    // a filter and a level that are left out, and ones that are given
    page = {50, {}};
    EXPECT_TRUE(spice_list_subckts(deck, {}, arg("name"), page, &json));
    EXPECT_TRUE(holds(taken(json), "\"total\":1"));
    EXPECT_TRUE(spice_list_subckts(deck, arg("zz"), arg("name"), page, &json));
    EXPECT_TRUE(holds(taken(json), "\"total\":0"));
    // a cursor past the end: an empty page
    page.cursor = arg("5");
    EXPECT_TRUE(spice_list_subckts(deck, {}, arg("copies"), page, &json));
    EXPECT_TRUE(holds(taken(json), "\"items\":[]"));
    page = {50, {}};
    EXPECT_TRUE(spice_diagnostics(deck, {}, page, &json));
    EXPECT_TRUE(holds(taken(json), "\"code\":\"title_line\""));
    EXPECT_TRUE(spice_diagnostics(deck, arg("error"), page, &json));
    EXPECT_TRUE(holds(taken(json), "\"total\":0"));
    spice_free_deck(deck);
}

TEST(CApi, TheJsonOfAnError) {
    TempFolder folder;
    string error;
    spice_deck* deck = load(write_deck(folder), plain_options(), error);
    ASSERT_NE(deck, nullptr);

    char* json = nullptr;
    EXPECT_FALSE(spice_subckt_info(deck, arg("lef"), {50, {}}, &json));
    const string not_found = taken(json);
    EXPECT_TRUE(holds(not_found, "{\"error\":{\"kind\":\"not_found\""));
    EXPECT_TRUE(holds(not_found, "\"suggestions\":[\"leaf\"]"));
    EXPECT_TRUE(holds(not_found, "\"what\":\"subckt\",\"name\":\"lef\""));

    EXPECT_FALSE(spice_net_info(deck, arg(""), arg("a"), arg("sideways"), {50, {}}, &json));
    const string bad = taken(json);
    EXPECT_TRUE(holds(bad, "\"kind\":\"bad_argument\""));
    EXPECT_FALSE(holds(bad, "\"what\""));
    EXPECT_FALSE(spice_diagnostics(deck, arg("loud"), {50, {}}, &json));
    EXPECT_TRUE(holds(taken(json), "\"kind\":\"bad_argument\""));
    EXPECT_FALSE(spice_subckt_text(deck, arg("leaf"), {50, arg("x")}, &json));
    EXPECT_TRUE(holds(taken(json), "\"kind\":\"bad_argument\""));
    spice_free_deck(deck);
}

TEST(CApi, ALoadThatFails) {
    TempFolder folder;
    const string main = write_deck(folder);
    string error;
    EXPECT_EQ(load((folder.path() / "nope.sp").string(), plain_options(), error), nullptr);
    EXPECT_TRUE(holds(error, "{\"error\":{\"kind\":\"io\""));
    EXPECT_TRUE(holds(error, "nope.sp"));

    spice_load_options options = plain_options();
    options.top = arg("nothing");
    EXPECT_EQ(load(main, options, error), nullptr);
    EXPECT_TRUE(holds(error, "\"kind\":\"no_top_level\""));

    options.top = arg("leaf");
    spice_deck* deck = load(main, options, error);
    ASSERT_NE(deck, nullptr);
    char* json = nullptr;
    EXPECT_TRUE(spice_summary(deck, &json));
    EXPECT_TRUE(holds(taken(json), "\"root\":\"subckt:leaf\""));
    spice_free_deck(deck);
}

TEST(CApi, TextsInPlaceOfFiles) {
    TempFolder folder;
    const string main = write_deck(folder);
    Texts texts;
    // (line 2 ends with a lone CR)
    texts.sub = ".subckt leaf p q\nr1 p q 1k\rr2 p q 2k\n.ends\n";
    spice_load_options options = plain_options();
    options.supply = supply_sub;
    options.supply_context = &texts;
    string error;
    spice_deck* deck = load(main, options, error);
    ASSERT_NE(deck, nullptr);
    EXPECT_EQ(texts.asked, 1);
    char* json = nullptr;
    // the element of the text, which the file does not have
    EXPECT_TRUE(spice_element_info(deck, arg("x1.r2"), &json));
    taken(json);
    // the lone CR of the text is a diagnostic of the deck
    EXPECT_TRUE(spice_diagnostics(deck, {}, {50, {}}, &json));
    EXPECT_TRUE(holds(taken(json), "sub.sp"));
    spice_free_deck(deck);

    texts.sub.clear();
    deck = load(main, options, error);
    ASSERT_NE(deck, nullptr);
    EXPECT_TRUE(spice_diagnostics(deck, arg("error"), {50, {}}, &json));
    EXPECT_TRUE(holds(taken(json), "the editor lost it"));
    spice_free_deck(deck);
}

