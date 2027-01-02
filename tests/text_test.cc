// The names of the engine on their own: the table of names
// (text/interner.h) and its hash, and the close names of a "did you mean"
// (text/close_names.h).
#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "text/chars.h"
#include "text/close_names.h"
#include "text/interner.h"
#include "text/natural_order.h"
#include "time_limit.h"

using spice::ascii_lower_8;
using spice::closest_names;
using spice::hash_ignore_case;
using spice::Interner;
using spice::NameChoice;
using spice::Sym;

TEST(Interner, IgnoreCase) {
    Interner names;
    Sym vdd = names.intern("VDD");
    EXPECT_EQ(names.intern("vdd"), vdd);
    EXPECT_EQ(names.intern("Vdd"), vdd);
    EXPECT_NE(names.intern("vss"), vdd);
    Sym found;
    EXPECT_TRUE(names.find("vDD", found));
    EXPECT_EQ(found, vdd);
    EXPECT_FALSE(names.find("gnd", found));
    EXPECT_FALSE(Interner().find("vdd", found));
}

TEST(Interner, NameIsKeptOnceInItsFirstSpelling) {
    Interner names;
    Sym vdd = names.intern("VDD");
    Sym net = names.intern("Net_Long_Name[12]");
    EXPECT_EQ(names.intern("vdd"), vdd);
    EXPECT_EQ(names.intern("NET_LONG_NAME[12]"), net);
    EXPECT_EQ(names.name(vdd), "VDD");
    EXPECT_EQ(names.name(net), "Net_Long_Name[12]");
    EXPECT_EQ(names.size(), 2u);

    // the empty name, and names that differ only after 8 bytes
    EXPECT_EQ(names.name(names.intern("")), "");
    Sym one = names.intern("abcdefgh1");
    Sym two = names.intern("ABCDEFGH2");
    EXPECT_NE(one, two);
    Sym found;
    EXPECT_TRUE(names.find("ABCDEFGH1", found));
    EXPECT_EQ(found, one);
    EXPECT_TRUE(names.find("abcdefgh2", found));
    EXPECT_EQ(found, two);

    // only ASCII letters ignore their case
    Sym accent = names.intern("\xC3\xA9");       // é
    EXPECT_FALSE(names.find("\xC3\x89", found)); // É
    EXPECT_TRUE(names.find("\xC3\xA9", found));
    EXPECT_EQ(found, accent);

    // many names: the table grows and keeps every name
    std::vector<Sym> syms;
    for (std::size_t n = 0; n < 10000; ++n) syms.push_back(names.intern("N" + std::to_string(n)));
    for (std::size_t n = 0; n < 10000; ++n) {
        EXPECT_TRUE(names.find("n" + std::to_string(n), found));
        EXPECT_EQ(found, syms[n]);
        EXPECT_EQ(names.name(syms[n]), "N" + std::to_string(n));
    }
}

// Names that differ only at bytes 7, 15 and 23, the top byte of each
// 8-byte word: 62^3 = 238,328 names. A hash that kept these bytes in its
// top bits would put them in a few slots, and each new name would be
// compared with thousands of others.
TEST(Hash, MixesEveryByte) {
    const std::string chars = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    std::vector<std::string> all;
    for (char a : chars) {
        for (char b : chars) {
            for (char c : chars) {
                all.push_back(std::string("net_bus") + a + "net_bus" + b + "net_bus" + c);
            }
        }
    }
    EXPECT_EQ(all.size(), 238328u);

    auto start = std::chrono::steady_clock::now();
    Interner names;
    for (const std::string& name : all) names.intern(name);
    const auto took = std::chrono::steady_clock::now() - start;
    // upper and lower case are one name: 36^3 names
    EXPECT_EQ(names.size(), 36u * 36 * 36);
    EXPECT_LT(took, time_limit(1s));

    // the low bits (the slot of the table) and the top bits both vary
    std::set<std::uint64_t> hashes, low, top;
    for (const std::string& name : all) {
        std::uint64_t hash = hash_ignore_case(name);
        hashes.insert(hash);
        low.insert(hash & 0xffff);
        top.insert(hash >> 57);
    }
    EXPECT_EQ(hashes.size(), 36u * 36 * 36);
    EXPECT_GT(low.size(), 30000u);
    EXPECT_EQ(top.size(), 128u);

    // one changed byte at any place changes the top bits of most names
    const std::string base = "abcdefghijklmnopqrstuvwx";
    for (std::size_t at = 0; at < base.size(); ++at) {
        std::set<std::uint64_t> tops;
        for (char digit = '0'; digit <= '9'; ++digit) {
            std::string name = base;
            name[at] = digit;
            tops.insert(hash_ignore_case(name) >> 57);
        }
        EXPECT_GE(tops.size(), 5u);
    }
}

TEST(Hash, IgnoresAsciiCase) {
    EXPECT_EQ(hash_ignore_case("AbC_[1]"), hash_ignore_case("aBc_[1]"));
    EXPECT_EQ(hash_ignore_case("ABCDEFGHIJKLMNOPQRSTUVWXYZ"),
              hash_ignore_case("abcdefghijklmnopqrstuvwxyz"));
    EXPECT_EQ(hash_ignore_case("X0.AAA"), hash_ignore_case("x0.aaa"));
    EXPECT_NE(hash_ignore_case("a"), hash_ignore_case("b"));
    EXPECT_NE(hash_ignore_case("a"), hash_ignore_case(std::string_view("a\0", 2)));
    // `@` and `[` are next to `A` and `Z`: not letters
    EXPECT_NE(hash_ignore_case("@"), hash_ignore_case("`"));
    EXPECT_NE(hash_ignore_case("["), hash_ignore_case("{"));
}

// Every byte value at every place of a word, beside bytes that are not
// letters and a character that is not ASCII
TEST(Hash, AsciiLower8) {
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
            EXPECT_EQ(std::memcmp(&lower, want, 8), 0);
        }
    }
}

// The names at most max(|wanted| / 3, 1) edits away, the closest first, then those that hold
// the name wanted. decks `name_backslash*` and `name_escape*`: HSPICE takes a `\` before a
// character that is no letter and no digit out of the name of a node or an element.
TEST(Names, ABackslash) {
    using namespace spice;
    EXPECT_EQ(name_key("U1.Q\\[1\\]"), "u1.q[1]");
    EXPECT_EQ(name_key("\\$93"), "$93");
    EXPECT_EQ(name_key("n\\b"), "n\\b");   // before a letter
    EXPECT_EQ(name_key("n\\1b"), "n\\1b"); // and a digit it stays
    EXPECT_EQ(name_key("n\\\\b"), "n\\b"); // `\\` is a `\`
    EXPECT_EQ(name_key("n\\"), "n\\");     // the last character
    EXPECT_EQ(without_escapes("Q\\[1\\]"), "Q[1]");

    EXPECT_TRUE(same_name("A\\[1\\]", "a[1]"));
    EXPECT_TRUE(same_name("a[1]", "a\\[1]"));
    EXPECT_FALSE(same_name("n\\b", "nb"));
    EXPECT_FALSE(same_name("a\\[1]", "a[2]"));

    // The hash of a path goes on over a `.` that a `\` is before.
    EXPECT_EQ(name_hash("X\\[1\\].n\\.b"), name_hash(".b", name_hash("x[1].n")));
    EXPECT_NE(name_hash("n\\b"), name_hash("nb"));

    // A character after a `\` does not end a name.
    EXPECT_EQ(name_run_len("n\\(b,c", true), 4u);
    EXPECT_EQ(name_run_len("n\\=b=1", true), 4u);
    EXPECT_EQ(name_run_len("n\\ b", true), 2u);
}

TEST(Names, InTheOrderOfTheirNumbers) {
    using spice::compare_natural;
    const std::vector<std::string> names = {"",     "7",     "A",     "a0",    "a1",
                                            "A2",   "a10",   "a010b", "a10b2", "a10b11",
                                            "a[2]", "a[10]", "a_1",   "ab",    "b"};
    for (size_t i = 0; i < names.size(); ++i) {
        for (size_t j = 0; j < names.size(); ++j) {
            const int order = compare_natural(names[i], names[j]);
            EXPECT_EQ((order > 0) - (order < 0), (i > j) - (i < j)) << names[i] << " " << names[j];
        }
    }
    EXPECT_EQ(compare_natural("X007", "x7"), 0);
}

TEST(CloseNames, ClosestFirst) {
    std::vector<NameChoice> names = {
        {"inv", "inv"}, {"nand2", "nand2"}, {"inv2", "inv2"}, {"buf", "buf"}};
    EXPECT_EQ(closest_names("invv", names), (std::vector<std::string>{"inv", "inv2"}));
    EXPECT_EQ(closest_names("INV", names), (std::vector<std::string>{"inv", "inv2"}));
    EXPECT_TRUE(closest_names("zzzzzz", names).empty());
    names.push_back({"big_inv_cell", "big_inv_cell"});
    EXPECT_EQ(closest_names("inv", names),
              (std::vector<std::string>{"inv", "inv2", "big_inv_cell"}));
}
