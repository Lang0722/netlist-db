// Tests of the parts of the query engine that are checked on their own:
// the table of names and the matching of names.
//
// The answers of the queries are tested on whole decks (see answers.py),
// not here.
#include <chrono>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "check.h"
#include "query/interner.h"
#include "query/names.h"

namespace {

using namespace spice;

// ------------------------------------------------------ the table of names

void test_names_ignore_case() {
    Interner names;
    Sym vdd = names.intern("VDD");
    CHECK(names.intern("vdd") == vdd);
    CHECK(names.intern("Vdd") == vdd);
    CHECK(names.intern("vss") != vdd);
    Sym found;
    CHECK(names.find("vDD", found) && found == vdd);
    CHECK(!names.find("gnd", found));
    CHECK(!Interner().find("vdd", found));
}

void test_a_name_is_kept_once_in_its_first_spelling() {
    Interner names;
    Sym vdd = names.intern("VDD");
    Sym net = names.intern("Net_Long_Name[12]");
    CHECK(names.intern("vdd") == vdd);
    CHECK(names.intern("NET_LONG_NAME[12]") == net);
    CHECK(names.name(vdd) == "VDD");
    CHECK(names.name(net) == "Net_Long_Name[12]");
    CHECK(names.size() == 2);

    // the empty name, and names that differ only after 8 bytes
    CHECK(names.name(names.intern("")) == "");
    Sym one = names.intern("abcdefgh1");
    Sym two = names.intern("ABCDEFGH2");
    CHECK(one != two);
    Sym found;
    CHECK(names.find("ABCDEFGH1", found) && found == one);
    CHECK(names.find("abcdefgh2", found) && found == two);

    // only ASCII letters ignore their case
    Sym accent = names.intern("\xC3\xA9"); // é
    CHECK(!names.find("\xC3\x89", found)); // É
    CHECK(names.find("\xC3\xA9", found) && found == accent);

    // many names: the table grows and keeps every name
    std::vector<Sym> syms;
    for (std::size_t n = 0; n < 10000; ++n) syms.push_back(names.intern("N" + std::to_string(n)));
    for (std::size_t n = 0; n < 10000; ++n) {
        CHECK(names.find("n" + std::to_string(n), found) && found == syms[n]);
        CHECK(names.name(syms[n]) == "N" + std::to_string(n));
    }
}

void test_the_deck_spells_a_builtin_name() {
    Interner names({"r", "w", "nmos", "W"});
    CHECK(names.size() == 3);
    Sym w = names.builtin("w");
    CHECK(names.name(w) == "w");
    CHECK(names.builtin("W") == w);
    CHECK(names.name(w) == "w");
    // `.param W=1` in the deck
    CHECK(names.intern("W") == w);
    CHECK(names.name(w) == "W");
    // the first spelling of the deck stays
    CHECK(names.intern("w") == w);
    CHECK(names.builtin("w") == w);
    CHECK(names.name(w) == "W");
    // a model type, and a net of that name
    Sym nmos = names.builtin("nmos");
    Sym x1 = names.intern("X1");
    CHECK(names.intern("NMOS") == nmos);
    CHECK(names.name(nmos) == "NMOS");
    CHECK(names.name(x1) == "X1");
    // a built-in name that the deck never spells keeps its spelling
    Sym r = names.builtin("r");
    CHECK(names.name(r) == "r");
    Sym found;
    CHECK(names.find("R", found) && found == r);
    // a name that is not built-in is added as usual
    Sym net = names.intern("Net1");
    CHECK(names.intern("NET1") == net);
    CHECK(names.name(net) == "Net1");
}

// Names that differ only at bytes 7, 15 and 23, the top byte of each
// 8-byte word: 62^3 = 238,328 names. A hash that kept these bytes in its
// top bits would put them in a few slots, and each new name would be
// compared with thousands of others.
void test_the_hash_mixes_every_byte() {
    const std::string chars = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    std::vector<std::string> all;
    for (char a : chars) {
        for (char b : chars) {
            for (char c : chars) {
                all.push_back(std::string("net_bus") + a + "net_bus" + b + "net_bus" + c);
            }
        }
    }
    CHECK(all.size() == 238328);

    auto start = std::chrono::steady_clock::now();
    Interner names;
    for (const std::string& name : all) names.intern(name);
    std::chrono::duration<double> seconds = std::chrono::steady_clock::now() - start;
    // upper and lower case are one name: 36^3 names
    CHECK(names.size() == 36 * 36 * 36);
    CHECK(seconds.count() < 1.0);

    // the low bits (the slot of the table) and the top bits both vary
    std::set<std::uint64_t> hashes, low, top;
    for (const std::string& name : all) {
        std::uint64_t hash = hash_ignore_case(name);
        hashes.insert(hash);
        low.insert(hash & 0xffff);
        top.insert(hash >> 57);
    }
    CHECK(hashes.size() == 36 * 36 * 36);
    CHECK(low.size() > 30000);
    CHECK(top.size() == 128);

    // one changed byte at any place changes the top bits of most names
    const std::string base = "abcdefghijklmnopqrstuvwx";
    for (std::size_t at = 0; at < base.size(); ++at) {
        std::set<std::uint64_t> tops;
        for (char digit = '0'; digit <= '9'; ++digit) {
            std::string name = base;
            name[at] = digit;
            tops.insert(hash_ignore_case(name) >> 57);
        }
        CHECK(tops.size() >= 5);
    }
}

void test_the_hash_ignores_ascii_case() {
    CHECK(hash_ignore_case("AbC_[1]") == hash_ignore_case("aBc_[1]"));
    CHECK(hash_ignore_case("ABCDEFGHIJKLMNOPQRSTUVWXYZ") ==
          hash_ignore_case("abcdefghijklmnopqrstuvwxyz"));
    CHECK(hash_ignore_case("X0.AAA") == hash_ignore_case("x0.aaa"));
    CHECK(hash_ignore_case("a") != hash_ignore_case("b"));
    CHECK(hash_ignore_case("a") != hash_ignore_case(std::string_view("a\0", 2)));
    // `@` and `[` are next to `A` and `Z`: not letters
    CHECK(hash_ignore_case("@") != hash_ignore_case("`"));
    CHECK(hash_ignore_case("[") != hash_ignore_case("{"));
}

// Every byte value at every place of a word, beside bytes that are not
// letters and a character that is not ASCII
void test_ascii_lower_8() {
    for (int byte = 0; byte < 256; ++byte) {
        for (int at = 0; at < 8; ++at) {
            unsigned char bytes[8] = {'A', 'z', '@', '[', '`', '{', 0xC3, 0x89};
            bytes[at] = static_cast<unsigned char>(byte);
            unsigned char want[8];
            for (int k = 0; k < 8; ++k) {
                bool upper = bytes[k] >= 'A' && bytes[k] <= 'Z';
                want[k] = upper ? static_cast<unsigned char>(bytes[k] + 0x20) : bytes[k];
            }
            std::uint64_t word;
            std::memcpy(&word, bytes, 8);
            std::uint64_t lower = ascii_lower_8(word);
            CHECK(std::memcmp(&lower, want, 8) == 0);
        }
    }
}

// ------------------------------------------------------- matching names

void test_glob() {
    CHECK(glob_matches("in*", "inv"));
    CHECK(glob_matches("*", ""));
    CHECK(glob_matches("?nv", "Inv"));
    CHECK(glob_matches("*a*b", "xaxxb"));
    CHECK(!glob_matches("n*", "inv"));
    CHECK(!glob_matches("inv?", "inv"));
    CHECK(glob_matches("IN*X", "inv_x"));
}

void test_edit_distance() {
    CHECK(edit_distance("invv", "inv") == 1);
    CHECK(edit_distance("INV", "inv") == 0);
    CHECK(edit_distance("", "abc") == 3);
    CHECK(edit_distance("kitten", "sitting") == 3);
}

void test_suggestions_are_closest_first() {
    std::vector<SuggestedName> names = {
        {"inv", "inv"}, {"nand2", "nand2"}, {"inv2", "inv2"}, {"buf", "buf"}};
    CHECK(suggest_names("invv", names) == (std::vector<std::string>{"inv", "inv2"}));
    CHECK(suggest_names("zzzzzz", names).empty());
    // a name that holds the wanted one comes after the close names
    names.push_back({"big_inv_cell", "big_inv_cell"});
    CHECK(suggest_names("inv", names) ==
          (std::vector<std::string>{"inv", "inv2", "big_inv_cell"}));
}

} // namespace

int main() {
    test_names_ignore_case();
    test_a_name_is_kept_once_in_its_first_spelling();
    test_the_deck_spells_a_builtin_name();
    test_the_hash_mixes_every_byte();
    test_the_hash_ignores_ascii_case();
    test_ascii_lower_8();
    test_glob();
    test_edit_distance();
    test_suggestions_are_closest_first();
    return test_result("query tests");
}
