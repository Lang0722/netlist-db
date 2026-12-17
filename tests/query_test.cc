// The parts of the query engine checked on their own: the table of names,
// the matching of names, the text of a statement, the nets that `.connect`
// joins, and the key of a net. (answers.py tests the answers on whole decks.)
#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "query/old/connect.h"
#include "text/interner.h"
#include "query/old/model.h"
#include "query/old/names.h"
#include "query/old/netkey.h"
#include "query/old/text.h"

using namespace spice::query;
using namespace spice::query::old;
using spice::Interner;
using spice::Sym;
using spice::ascii_lower_8;
using spice::hash_ignore_case;

namespace {

using Strings = std::vector<std::string>;

// A top level with the statements `statements` (`node1 node2`; a `+`
// before a statement of an `.alter` block) and the `.global` names
// `globals`, and what its statements do when every node is used
struct Connected {
    Database db;
    ConnectUnion outcome;
};

Connected connected(const Strings& statements, const Strings& globals) {
    Connected c;
    c.db.defs.emplace_back();
    for (std::string_view statement : statements) {
        ConnectDef connect;
        if (statement[0] == '+') {
            connect.alter = 1;
            statement.remove_prefix(1);
        }
        const std::size_t space = statement.find(' ');
        connect.node1 = c.db.names.intern(statement.substr(0, space));
        connect.node2 = c.db.names.intern(statement.substr(space + 1));
        c.db.defs[0].connects.push_back(connect);
    }
    for (const char* name : {"a", "b", "c", "d", "e", "n", "m", "vdd", "vss"}) {
        c.db.names.intern(name);
    }
    for (const std::string& global : globals) c.db.globals.push_back(c.db.names.intern(global));
    c.outcome = join_connects(c.db, c.db.defs[0], [](std::uint32_t) { return true; });
    // the invariants that connect.h states
    for (const auto& joined : c.outcome.to) EXPECT_EQ(c.outcome.nets.count(joined.second), 1u);
    for (const auto& net : c.outcome.nets) EXPECT_EQ(c.outcome.to.count(net.first), 0u);
    return c;
}

// The name that each of `names` keeps after `statements`
Strings kept(const Strings& statements, const Strings& globals, const Strings& names) {
    const Connected c = connected(statements, globals);
    Strings result;
    for (const std::string& name : names) {
        Sym sym;
        EXPECT_TRUE(c.db.names.find(name, sym));
        const std::uint32_t key = c.outcome.key(net_key(c.db, sym));
        result.push_back(key == kGroundKey ? "0" : std::string(c.db.name(Sym{key})));
    }
    return result;
}

// The statements of `statements` that replace ground, each with the name
// that its net keeps (`1 a`)
Strings ground_lost(const Strings& statements) {
    const Connected c = connected(statements, {});
    Strings lost;
    for (const ConnectUnion::GroundLost& l : c.outcome.ground_lost) {
        lost.push_back(std::to_string(l.statement) + " " + std::string(c.db.name(Sym{l.kept})));
    }
    return lost;
}

} // namespace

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
    Sym accent = names.intern("\xC3\xA9"); // é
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

TEST(Interner, DeckSpellsABuiltinName) {
    Interner names({"r", "w", "nmos", "W"});
    EXPECT_EQ(names.size(), 3u);
    Sym w = names.builtin("w");
    EXPECT_EQ(names.name(w), "w");
    EXPECT_EQ(names.builtin("W"), w);
    EXPECT_EQ(names.name(w), "w");
    // `.param W=1` in the deck
    EXPECT_EQ(names.intern("W"), w);
    EXPECT_EQ(names.name(w), "W");
    // the first spelling of the deck stays
    EXPECT_EQ(names.intern("w"), w);
    EXPECT_EQ(names.builtin("w"), w);
    EXPECT_EQ(names.name(w), "W");
    // a model type, and a net of that name
    Sym nmos = names.builtin("nmos");
    Sym x1 = names.intern("X1");
    EXPECT_EQ(names.intern("NMOS"), nmos);
    EXPECT_EQ(names.name(nmos), "NMOS");
    EXPECT_EQ(names.name(x1), "X1");
    // a built-in name that the deck never spells keeps its spelling
    Sym r = names.builtin("r");
    EXPECT_EQ(names.name(r), "r");
    Sym found;
    EXPECT_TRUE(names.find("R", found));
    EXPECT_EQ(found, r);
    // a name that is not built-in is added as usual
    Sym net = names.intern("Net1");
    EXPECT_EQ(names.intern("NET1"), net);
    EXPECT_EQ(names.name(net), "Net1");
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
    std::chrono::duration<double> seconds = std::chrono::steady_clock::now() - start;
    // upper and lower case are one name: 36^3 names
    EXPECT_EQ(names.size(), 36u * 36 * 36);
    EXPECT_LT(seconds.count(), 1.0);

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

TEST(NameMatch, Glob) {
    EXPECT_TRUE(glob_matches("in*", "inv"));
    EXPECT_TRUE(glob_matches("*", ""));
    EXPECT_TRUE(glob_matches("?nv", "Inv"));
    EXPECT_TRUE(glob_matches("*a*b", "xaxxb"));
    EXPECT_FALSE(glob_matches("n*", "inv"));
    EXPECT_FALSE(glob_matches("inv?", "inv"));
    EXPECT_TRUE(glob_matches("IN*X", "inv_x"));
}

TEST(NameMatch, EditDistance) {
    EXPECT_EQ(edit_distance("invv", "inv"), 1u);
    EXPECT_EQ(edit_distance("INV", "inv"), 0u);
    EXPECT_EQ(edit_distance("", "abc"), 3u);
    EXPECT_EQ(edit_distance("kitten", "sitting"), 3u);
}

TEST(NameMatch, SuggestionsAreClosestFirst) {
    std::vector<SuggestedName> names = {
        {"inv", "inv"}, {"nand2", "nand2"}, {"inv2", "inv2"}, {"buf", "buf"}};
    EXPECT_EQ(suggest_names("invv", names), (std::vector<std::string>{"inv", "inv2"}));
    EXPECT_TRUE(suggest_names("zzzzzz", names).empty());
    // a name that holds the wanted one comes after the close names
    names.push_back({"big_inv_cell", "big_inv_cell"});
    EXPECT_EQ(suggest_names("inv", names),
              (std::vector<std::string>{"inv", "inv2", "big_inv_cell"}));
}

// The memo gives the line that `line_at` gives, for every place of a text
// (in each order of the places, also past its end and inside a character
// of several bytes) and for two files in turn.
TEST(StatementText, LineMemoGivesTheLine) {
    std::string a = "r1 a b 1k\n\n  .param \xC2\xB5=1 q \r\n" + std::string(300, 'x') + "\nlast";
    std::string b = "one line";
    LineMemo memo;
    auto check_at = [&](std::size_t at) {
        EXPECT_EQ(memo.line_at(0, a, at), line_at(a, at));
        std::size_t at_b = at % (b.size() + 2);
        EXPECT_EQ(memo.line_at(1, b, at_b), line_at(b, at_b));
        EXPECT_EQ(memo.line_at(0, a, at), line_at(a, at));
    };
    for (std::size_t at = 0; at < a.size() + 3; ++at) check_at(at);
    for (std::size_t at = a.size() + 3; at-- > 0;) check_at(at);
    EXPECT_EQ(line_at(a, 12), ".param \xC2\xB5=1 q");
    EXPECT_EQ(line_at(a, a.size()), "last");
    EXPECT_EQ(line_at(a, 40), std::string(120, 'x') + "...");
}

// The `=` of a comparison is never the `=` of `r=`, in a value (each
// operator, with and without spaces) or in the place of a key.
TEST(StatementText, KeywordsPassOverComparisons) {
    // the nodes end at byte 6: `r` is at 7, its `=` at 8
    auto found_at = [](const std::string& text, std::size_t last_value) {
        Keywords found;
        return keywords(text, 6, "r", found) && found.first_key.start == 7 &&
               found.first_key.end == 8 && found.last_value == last_value;
    };
    for (std::string op : {"==", "<=", ">=", "!="}) {
        SCOPED_TRACE(op);
        EXPECT_TRUE(found_at("r1 a b r=x" + op + "y?1:2", 9));
        EXPECT_TRUE(found_at("r1 a b r=x " + op + " y ? 1 : 2", 9));
        EXPECT_TRUE(found_at("r1 a b r=x" + op + "y?1:2 tc1=x" + op + "y", 9));
        // the last `r=` wins
        std::string twice = "r1 a b r=x" + op + "y r=1k";
        EXPECT_TRUE(found_at(twice, twice.rfind('=') + 1));
        // in the place of a key
        Keywords found;
        EXPECT_FALSE(keywords("r1 a b r" + op + "1k", 6, "r", found));
    }
}

// A value on one line: the `+` lines are joined and the comments are left
// out, but what HSPICE rejects stays in the text.
TEST(StatementText, OneLineKeepsWhatHspiceRejects) {
    EXPECT_EQ(one_line("1 2\n+ 3 $ note\n* note\n+ 4", false), "1 2 3 4");
    EXPECT_EQ(quote_fault(one_line("a+\n* note\n+b'", true)), QuoteFault::CommentLine);
    EXPECT_EQ(raw_quote_fault("a+\n* note\n+b'", true), QuoteFault::CommentLine);
    EXPECT_EQ(raw_quote_fault("f(1,\n* note\n+ 2)", false), QuoteFault::ParenCommentLine);
    EXPECT_EQ(one_line("a $ b'", true), "a $ b'");
    EXPECT_EQ(raw_quote_fault("a $ b'", true), QuoteFault::Dollar);
    EXPECT_EQ(raw_quote_fault("a $ b'", false), QuoteFault::None);
}

// The tokens of an R line before its `key=value` words, and the `=` that
// ends the line before the `+` line of its value.
TEST(StatementText, TokensOfAStatement) {
    std::string text = "R1 a b rval 0.004 '1 + 2' $ note\n* note\n+ 1e-5 r = 5k\n+ tc1=\n\n+ 2";
    std::vector<std::string_view> words = positional_words(text, 6, 9);
    EXPECT_EQ(words, (std::vector<std::string_view>{"rval", "0.004", "'1 + 2'", "1e-5"}));
    TextRange token;
    EXPECT_TRUE(number_token(text, 11, 0.004, token));
    EXPECT_EQ(token.start, 12u);
    EXPECT_EQ(token.end, 17u);
    EXPECT_FALSE(number_token(text, 11, 0.005, token));
    EXPECT_EQ(keyword_before(text, text.find("5k"), "R", true), "r");
    EXPECT_TRUE(keyword_before(text, text.find("0.004"), "rval", true).empty());
    EXPECT_EQ(keyword_before(text, text.find("0.004"), "RVAL", false), "rval");
    EXPECT_TRUE(after_eq(text, text.size() - 1));
    EXPECT_TRUE(after_eq(text, text.find("5k")));
    EXPECT_FALSE(after_eq(text, text.find("1e-5")));
    EXPECT_EQ(pwl_values("0 1, 1n '2 + 1' (3 4) R td=1n"),
              (std::vector<std::string_view>{"0", "1", "1n", "'2 + 1'", "(3 4)"}));
}

TEST(Connect, OldestGroupKeepsItsName) {
    // The decks of `scripts/hspice_kit/connect` are named here.
    const Strings abc{"a", "b", "c"};
    // `connect_basic`
    EXPECT_EQ(kept({"a b"}, {}, abc), (Strings{"a", "a", "c"}));
    // `connect_chain`, `connect_chain_rev`
    EXPECT_EQ(kept({"a b", "b c"}, {}, abc), (Strings{"a", "a", "a"}));
    EXPECT_EQ(kept({"b c", "a b"}, {}, abc), (Strings{"b", "b", "b"}));
    // `connect_second_kept`, `connect_first_replaced`
    EXPECT_EQ(kept({"a b", "c b"}, {}, abc), (Strings{"a", "a", "a"}));
    EXPECT_EQ(kept({"a b", "c a"}, {}, abc), (Strings{"a", "a", "a"}));
    EXPECT_EQ(kept({"a b", "a b", "b a"}, {}, abc), (Strings{"a", "a", "c"}));
    // Two groups: the name of the older one, whatever the order of the
    // names (`connect2_two_groups`, `connect2_groups_rev`) and the sizes
    // (`connect2_group_sizes`)
    const Strings abcde{"a", "b", "c", "d", "e"};
    const Strings four{"a", "a", "a", "a", "e"};
    EXPECT_EQ(kept({"a b", "c d", "b d"}, {}, abcde), four);
    EXPECT_EQ(kept({"a b", "c d", "d b"}, {}, abcde), four);
    EXPECT_EQ(kept({"a b", "c d", "e c", "a d"}, {}, abcde), Strings(5, "a"));
    // A group of three that joins an older group of two
    EXPECT_EQ(kept({"d e", "a b", "c a", "a d"}, {}, abcde), Strings(5, "d"));
    // Nothing to join
    EXPECT_EQ(kept({"a a", "A a"}, {}, abc), abc);
    EXPECT_FALSE(connected({"a a"}, {}).outcome.joins());
    // `.alter` statements are not applied.
    EXPECT_EQ(kept({"a b", "+a c"}, {}, abc), (Strings{"a", "a", "c"}));
}

TEST(Connect, GroundThenTheKeptNameWins) {
    const Strings names{"n", "m", "vdd", "vss"};
    EXPECT_EQ(kept({"0 n"}, {}, names), (Strings{"0", "m", "vdd", "vss"}));
    EXPECT_EQ(kept({"n gnd"}, {}, names), (Strings{"0", "m", "vdd", "vss"}));
    EXPECT_EQ(kept({"n m", "m Ground"}, {}, names), (Strings{"0", "0", "vdd", "vss"}));
    // The kept name, `.global` or not (`connect3_global_first`,
    // `connect2_global_used`, `connect3_global_joins_group`,
    // `connect2_two_globals_used`)
    EXPECT_EQ(kept({"vdd n"}, {"vdd"}, names), (Strings{"vdd", "m", "vdd", "vss"}));
    EXPECT_EQ(kept({"n vdd"}, {"vdd"}, names), (Strings{"n", "m", "n", "vss"}));
    EXPECT_EQ(kept({"n m", "vdd n"}, {"vdd"}, names), (Strings{"n", "n", "n", "vss"}));
    EXPECT_EQ(kept({"vdd vss"}, {"vdd", "vss"}, names), (Strings{"n", "m", "vdd", "vdd"}));
    EXPECT_EQ(kept({"vss n", "vdd n"}, {"vdd", "vss"}, names),
              (Strings{"vss", "m", "vss", "vss"}));
    EXPECT_EQ(kept({"vdd 0"}, {"vdd"}, names), (Strings{"n", "m", "0", "vss"}));
}

TEST(Connect, GroundReplacedIsMarked) {
    // Decks `connect_ground_first`, `connect_ground_second`,
    // `connect3_ground_joins_group`, `connect3_ground_group_second`
    EXPECT_TRUE(ground_lost({"0 n"}).empty());
    EXPECT_TRUE(ground_lost({"0 a", "b a"}).empty());
    EXPECT_EQ(ground_lost({"n 0"}), (Strings{"0 n"}));
    EXPECT_EQ(ground_lost({"a b", "0 a"}), (Strings{"1 a"}));
    // Once only
    EXPECT_EQ(ground_lost({"a b", "0 a", "c 0"}), (Strings{"1 a"}));
}

// The table of the ground names of a deck gives the key that the rule on
// the names gives.
TEST(NetKey, GroundTableIsTheRule) {
    Database db;
    std::vector<Sym> all;
    for (const char* name : {"GND", "x", "Ground", "0", "gnd!", "gnd_1", "00", "ground!"}) {
        all.push_back(db.names.intern(name));
    }
    const GroundSyms table(db);
    for (Sym name : all) EXPECT_EQ(table.key(name), net_key(db, name));
    EXPECT_EQ(net_key(db, all[0]), kGroundKey);
    EXPECT_EQ(net_key(db, all[1]), all[1].index);
    EXPECT_EQ(asked_key(db, "GROUND"), kGroundKey);
    EXPECT_EQ(asked_key(db, "X"), all[1].index);
    EXPECT_EQ(asked_key(db, "nosuch"), kNoKey);
}
