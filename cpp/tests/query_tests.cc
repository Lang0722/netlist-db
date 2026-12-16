// Tests of the parts of the query engine that are checked on their own:
// the table of names, the matching of names, the reading of the text of a
// statement, the nets that `.connect` statements join, and the key of a
// net.
//
// The answers of the queries are tested on whole decks (see answers.py),
// not here.
#include <chrono>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "check.h"
#include "query/connect.h"
#include "query/interner.h"
#include "query/model.h"
#include "query/names.h"
#include "query/netkey.h"
#include "query/text.h"

namespace {

using namespace spice::query;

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

// --------------------------------------------------- the text of a statement

// The memo gives the line that `line_at` gives, for every place of a text
// (in each order of the places, also past its end and inside a character
// of several bytes) and for two files in turn.
void test_line_memo_gives_the_line() {
    std::string a = "r1 a b 1k\n\n  .param \xC2\xB5=1 q \r\n" + std::string(300, 'x') + "\nlast";
    std::string b = "one line";
    LineMemo memo;
    auto check_at = [&](std::size_t at) {
        CHECK(memo.line_at(0, a, at) == line_at(a, at));
        std::size_t at_b = at % (b.size() + 2);
        CHECK(memo.line_at(1, b, at_b) == line_at(b, at_b));
        CHECK(memo.line_at(0, a, at) == line_at(a, at));
    };
    for (std::size_t at = 0; at < a.size() + 3; ++at) check_at(at);
    for (std::size_t at = a.size() + 3; at-- > 0;) check_at(at);
    CHECK(line_at(a, 12) == ".param \xC2\xB5=1 q");
    CHECK(line_at(a, a.size()) == "last");
    CHECK(line_at(a, 40) == std::string(120, 'x') + "...");
}

// The `=` of a comparison is never the `=` of `r=`, in a value (each
// operator, with and without spaces) or in the place of a key.
void test_keywords_pass_over_comparisons() {
    // the nodes end at byte 6: `r` is at 7, its `=` at 8
    auto found_at = [](const std::string& text, std::size_t last_value) {
        Keywords found;
        return keywords(text, 6, "r", found) && found.first_key.start == 7 &&
               found.first_key.end == 8 && found.last_value == last_value;
    };
    for (std::string op : {"==", "<=", ">=", "!="}) {
        CHECK(found_at("r1 a b r=x" + op + "y?1:2", 9));
        CHECK(found_at("r1 a b r=x " + op + " y ? 1 : 2", 9));
        CHECK(found_at("r1 a b r=x" + op + "y?1:2 tc1=x" + op + "y", 9));
        // the last `r=` wins
        std::string twice = "r1 a b r=x" + op + "y r=1k";
        CHECK(found_at(twice, twice.rfind('=') + 1));
        // in the place of a key
        Keywords found;
        CHECK(!keywords("r1 a b r" + op + "1k", 6, "r", found));
    }
}

// A value on one line: the `+` lines are joined and the comments are left
// out, but what HSPICE rejects stays in the text.
void test_one_line_keeps_what_hspice_rejects() {
    CHECK(one_line("1 2\n+ 3 $ note\n* note\n+ 4", false) == "1 2 3 4");
    CHECK(quote_fault(one_line("a+\n* note\n+b'", true)) == QuoteFault::CommentLine);
    CHECK(raw_quote_fault("a+\n* note\n+b'", true) == QuoteFault::CommentLine);
    CHECK(raw_quote_fault("f(1,\n* note\n+ 2)", false) == QuoteFault::ParenCommentLine);
    CHECK(one_line("a $ b'", true) == "a $ b'");
    CHECK(raw_quote_fault("a $ b'", true) == QuoteFault::Dollar);
    CHECK(raw_quote_fault("a $ b'", false) == QuoteFault::None);
}

// The tokens of an R line before its `key=value` words, and the `=` that
// ends the line before the `+` line of its value.
void test_tokens_of_a_statement() {
    std::string text = "R1 a b rval 0.004 '1 + 2' $ note\n* note\n+ 1e-5 r = 5k\n+ tc1=\n\n+ 2";
    std::vector<std::string_view> words = positional_words(text, 6, 9);
    CHECK(words == (std::vector<std::string_view>{"rval", "0.004", "'1 + 2'", "1e-5"}));
    TextRange token;
    CHECK(number_token(text, 11, 0.004, token) && token.start == 12 && token.end == 17);
    CHECK(!number_token(text, 11, 0.005, token));
    CHECK(keyword_before(text, text.find("5k"), "R", true) == "r");
    CHECK(keyword_before(text, text.find("0.004"), "rval", true).empty());
    CHECK(keyword_before(text, text.find("0.004"), "RVAL", false) == "rval");
    CHECK(after_eq(text, text.size() - 1));
    CHECK(after_eq(text, text.find("5k")));
    CHECK(!after_eq(text, text.find("1e-5")));
    CHECK(pwl_values("0 1, 1n '2 + 1' (3 4) R td=1n") ==
          (std::vector<std::string_view>{"0", "1", "1n", "'2 + 1'", "(3 4)"}));
}

// -------------------------------------------- the nets that `.connect` joins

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
    // What connect.h states of an outcome
    for (const auto& joined : c.outcome.to) CHECK(c.outcome.nets.count(joined.second) == 1);
    for (const auto& net : c.outcome.nets) CHECK(c.outcome.to.count(net.first) == 0);
    return c;
}

// The name that each of `names` keeps after `statements`
Strings kept(const Strings& statements, const Strings& globals, const Strings& names) {
    const Connected c = connected(statements, globals);
    Strings result;
    for (const std::string& name : names) {
        Sym sym;
        CHECK(c.db.names.find(name, sym));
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

void test_the_oldest_group_keeps_its_name() {
    // The decks of `scripts/hspice_kit/connect` are named here.
    const Strings abc{"a", "b", "c"};
    // `connect_basic`
    CHECK(kept({"a b"}, {}, abc) == (Strings{"a", "a", "c"}));
    // `connect_chain`, `connect_chain_rev`
    CHECK(kept({"a b", "b c"}, {}, abc) == (Strings{"a", "a", "a"}));
    CHECK(kept({"b c", "a b"}, {}, abc) == (Strings{"b", "b", "b"}));
    // `connect_second_kept`, `connect_first_replaced`
    CHECK(kept({"a b", "c b"}, {}, abc) == (Strings{"a", "a", "a"}));
    CHECK(kept({"a b", "c a"}, {}, abc) == (Strings{"a", "a", "a"}));
    CHECK(kept({"a b", "a b", "b a"}, {}, abc) == (Strings{"a", "a", "c"}));
    // Two groups: the name of the older one, whatever the order of the
    // names (`connect2_two_groups`, `connect2_groups_rev`) and the sizes
    // (`connect2_group_sizes`)
    const Strings abcde{"a", "b", "c", "d", "e"};
    const Strings four{"a", "a", "a", "a", "e"};
    CHECK(kept({"a b", "c d", "b d"}, {}, abcde) == four);
    CHECK(kept({"a b", "c d", "d b"}, {}, abcde) == four);
    CHECK(kept({"a b", "c d", "e c", "a d"}, {}, abcde) == Strings(5, "a"));
    // A group of three that joins an older group of two
    CHECK(kept({"d e", "a b", "c a", "a d"}, {}, abcde) == Strings(5, "d"));
    // Nothing to join
    CHECK(kept({"a a", "A a"}, {}, abc) == abc);
    CHECK(!connected({"a a"}, {}).outcome.joins());
    // `.alter` statements are not applied.
    CHECK(kept({"a b", "+a c"}, {}, abc) == (Strings{"a", "a", "c"}));
}

void test_ground_then_the_kept_name_wins() {
    const Strings names{"n", "m", "vdd", "vss"};
    CHECK(kept({"0 n"}, {}, names) == (Strings{"0", "m", "vdd", "vss"}));
    CHECK(kept({"n gnd"}, {}, names) == (Strings{"0", "m", "vdd", "vss"}));
    CHECK(kept({"n m", "m Ground"}, {}, names) == (Strings{"0", "0", "vdd", "vss"}));
    // The kept name, `.global` or not (`connect3_global_first`,
    // `connect2_global_used`, `connect3_global_joins_group`,
    // `connect2_two_globals_used`)
    CHECK(kept({"vdd n"}, {"vdd"}, names) == (Strings{"vdd", "m", "vdd", "vss"}));
    CHECK(kept({"n vdd"}, {"vdd"}, names) == (Strings{"n", "m", "n", "vss"}));
    CHECK(kept({"n m", "vdd n"}, {"vdd"}, names) == (Strings{"n", "n", "n", "vss"}));
    CHECK(kept({"vdd vss"}, {"vdd", "vss"}, names) == (Strings{"n", "m", "vdd", "vdd"}));
    CHECK(kept({"vss n", "vdd n"}, {"vdd", "vss"}, names) == (Strings{"vss", "m", "vss", "vss"}));
    CHECK(kept({"vdd 0"}, {"vdd"}, names) == (Strings{"n", "m", "0", "vss"}));
}

void test_ground_replaced_is_marked() {
    // Decks `connect_ground_first`, `connect_ground_second`,
    // `connect3_ground_joins_group`, `connect3_ground_group_second`
    CHECK(ground_lost({"0 n"}).empty());
    CHECK(ground_lost({"0 a", "b a"}).empty());
    CHECK(ground_lost({"n 0"}) == (Strings{"0 n"}));
    CHECK(ground_lost({"a b", "0 a"}) == (Strings{"1 a"}));
    // Once only
    CHECK(ground_lost({"a b", "0 a", "c 0"}) == (Strings{"1 a"}));
}

// ------------------------------------------------------- the key of a net

// The table of the ground names of a deck gives the key that the rule on
// the names gives.
void test_ground_table_is_the_rule() {
    Database db;
    std::vector<Sym> all;
    for (const char* name : {"GND", "x", "Ground", "0", "gnd!", "gnd_1", "00", "ground!"}) {
        all.push_back(db.names.intern(name));
    }
    const GroundSyms table(db);
    for (Sym name : all) CHECK(table.key(name) == net_key(db, name));
    CHECK(net_key(db, all[0]) == kGroundKey && net_key(db, all[1]) == all[1].index);
    CHECK(asked_key(db, "GROUND") == kGroundKey && asked_key(db, "X") == all[1].index);
    CHECK(asked_key(db, "nosuch") == kNoKey);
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
    test_line_memo_gives_the_line();
    test_keywords_pass_over_comparisons();
    test_one_line_keeps_what_hspice_rejects();
    test_tokens_of_a_statement();
    test_the_oldest_group_keeps_its_name();
    test_ground_then_the_kept_name_wins();
    test_ground_replaced_is_marked();
    test_ground_table_is_the_rule();
    return test_result("query tests");
}
