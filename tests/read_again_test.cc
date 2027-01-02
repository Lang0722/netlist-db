// A netlist that is read again (LoadOptions::before): the files that did not change are taken over,
// and the result is the one of a read from scratch. Each read here is done in both ways.
#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "deck/file_read.h"
#include "deck/include_lines.h"
#include "deck/paths.h"
#include "deck/same_deck.h"
#include "language/deck.h"
#include "query_kit.h"
#include "text/decode.h"

using namespace query_kit;
namespace fs = std::filesystem;
using spice::Changed;
using spice::SourceFile;
using std::string;

namespace {

using Read = std::shared_ptr<const Parsed>; // null: the netlist cannot be read

// ------------------------------------------ what a read says, as a text

void tell(const spice::Diagnostic& one, std::ostream& out) {
    out << "\n" << kind_name(one.kind) << " " << one.pos.line << ":" << one.pos.start;
    out << " " << one.at.line << ":" << one.at.start << "+" << one.at.len << " " << one.message;
}

void tell(const spice::Scope& scope, std::ostream& out) {
    for (const spice::Record& record : scope.order) {
        out << static_cast<int>(record.kind) << "." << record.index << " ";
        if (record.kind != spice::RecordKind::Subckt) continue;
        tell(scope.subckts[record.index].body, out);
        out << "| ";
    }
    for (const spice::Diagnostic& one : scope.diagnostics) tell(one, out);
}

// All of the files, and where each include line leads
void tell(const spice::Deck& deck, std::ostream& out) {
    for (std::size_t k = 0; k < deck.files.size(); ++k) {
        const SourceFile& file = *deck.files[k];
        out << "\n== " << file.path << " [" << file.section << "] top " << file.is_top << " title "
            << static_cast<int>(file.title_line) << file.title_info.skipped << " from line "
            << file.first_line << ", binary " << file.is_binary << ", `\\` " << file.has_backslash
            << ", after the end " << file.after_end.line << ", read as "
            << (deck.reads[k] == nullptr ? "nothing" : deck.reads[k]->name) << ", other bytes "
            << file.first_non_utf8;
        for (const std::uint32_t line : file.lone_cr) out << " cr " << line;
        for (const std::uint32_t line : file.semicolon) out << " ; " << line;
        for (const auto& piece : file.joins.pieces) out << " joined " << piece.written;
        out << "\n" << file.text << "\n";
        tell(file.root, out);
        spice::for_each_include(file.root, [&](const spice::Include& line) {
            const spice::IncludeResult& to = deck.included(line);
            out << "\nline " << line.pos.line << " to " << to.file << to.path << " " << to.section;
            if (!to.ok()) tell(to.error, out);
        });
    }
    out << "\ntops";
    for (const std::uint32_t top : deck.top_files) out << " " << top;
    out << ", includes " << deck.includes.size() << ", sections";
    for (const bool is_matched : deck.lib_override_matched) out << " " << is_matched;
}

string told(const Read& read, const LoadOptions& options, LoadError& error) {
    if (read == nullptr) return to_json(error);
    std::ostringstream out;
    tell(read->deck, out);
    const Net net(Session::of_parse(read, options, error));
    if (!net.loaded()) return out.str() + to_json(error);
    out << "\n" << to_json(net.summary());
    for (const DiagnosticRow& row : all_diags(net)) {
        out << "\n" << row.code << " " << row.loc.file << ":" << row.loc.line << " " << row.message;
    }
    out << "\n" << to_json(net.devices("", "", all_page()).answer);
    out << "\n" << to_json(net.list_subckts("", SubcktSort::Name, all_page()).answer);
    for (std::size_t k = 1; k < read->netlists.size(); ++k) {
        const spice::Level& top = read->netlists[k]->top;
        out << "\nsection " << k << ": " << top.params.size() << " " << top.models.size() << " "
            << top.elements.size() << " " << read->netlists[k]->diagnostics.size();
    }
    return out.str();
}

// ------------------------------------------------------ the two reads

// A read that takes over what it can of `before`. The one from scratch must say the same. And
// whether something has changed is known without a parse, too
Read read(LoadOptions options, const Read& before = nullptr) {
    LoadError fault, plain_fault;
    const Read plain = Session::parse(options, plain_fault);
    options.before = before;
    Read now = Session::parse(options, fault);
    EXPECT_EQ(told(now, options, fault), told(plain, options, plain_fault));
    if (before != nullptr) {
        EXPECT_EQ(Session::changed(options),
                  now == nullptr ? Changed::Yes : spice::changed(before->deck, now->deck));
    }
    return now;
}
Read read(const string& path, const Read& before = nullptr) {
    return read(options_for(path), before);
}

// The file of a deck whose name ends so, or its section; null: there is none
std::shared_ptr<const SourceFile> file_in(const Read& read, const string& name,
                                          const string& section = "") {
    for (const auto& file : read->deck.files) {
        if (file->section == section && ends_with(file->path, name)) return file;
    }
    return nullptr;
}

// Was it taken over, and not parsed again?
bool is_kept(const Read& now, const Read& before, const string& name, const string& section = "") {
    const auto file = file_in(now, name, section);
    EXPECT_NE(file, nullptr) << name << " " << section;
    return file != nullptr && file == file_in(before, name, section);
}

// Is all that was computed of the one true for the other?
bool is_same(const Read& now, const Read& before) { return now->netlists == before->netlists; }

// Until the disk can prove that nobody has written a file of `folder` since (FileStamp)
void wait_for_certain(const TempFolder& folder) {
    for (const auto& entry : fs::recursive_directory_iterator(folder.path())) {
        while (entry.is_regular_file() && !spice::FileStamp::of(entry.path().string()).is_certain) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }
}

const string kMain = "* deck\n.include 'sub/cells.inc'\n.lib 'models.lib' tt\nx1 a 0 load\n"
                     "m1 a b 0 0 nch w=1u l=1u\nv1 a 0 1\n.end\n";
const string kCells = ".subckt load a b\nr1 a b 1k\n.ends\n";
const string kModels = ".lib tt\n.model nch nmos level=1 vto=0.4\n.endl\n"
                       ".lib ff\n.model nch nmos level=1 vto=0.3\n.endl\n";

// A netlist with a file of cells and a library
struct Example {
    TempFolder folder;
    string main = folder.write("main.sp", kMain).string();

    Example() {
        folder.write("sub/cells.inc", kCells);
        folder.write("models.lib", kModels);
    }
};

} // namespace

// ------------------------------------------------------- what is taken over

TEST(ReadAgain, OnlyWhatChangedIsParsedAgain) {
    const Example at;
    const Read was = read(at.main);
    at.folder.write("main.sp", replaced(kMain, "w=1u", "w=2u"));
    const Read now = read(at.main, was);
    EXPECT_FALSE(is_kept(now, was, "main.sp"));
    EXPECT_TRUE(is_kept(now, was, "cells.inc"));
    EXPECT_TRUE(is_kept(now, was, "models.lib", "tt"));
    EXPECT_FALSE(is_same(now, was));

    // an included file alone
    at.folder.write("sub/cells.inc", replaced(kCells, "1k", "2k"));
    const Read later = read(at.main, now);
    EXPECT_TRUE(is_kept(later, now, "main.sp"));
    EXPECT_FALSE(is_kept(later, now, "cells.inc"));
    EXPECT_FALSE(is_same(later, now));
}

// Then all that was computed about the netlist stays true
TEST(ReadAgain, NothingChanged) {
    const Example at;
    const Read was = read(at.main);
    const Read now = read(at.main, was);
    EXPECT_TRUE(is_same(now, was));
    EXPECT_EQ(now->netlists, was->netlists);
    // another date alone is no change
    fs::last_write_time(at.main, fs::last_write_time(at.main) - std::chrono::hours(1));
    EXPECT_TRUE(is_same(read(at.main, now), was));
}

// The text of a file is not read when its stamp proves that nobody has written it: each of the ways
// to write it is seen all the same
TEST(ReadAgain, AFileIsNotReadWhenNobodyHasWrittenIt) {
    const Example at;
    wait_for_certain(at.folder);
    const Read was = read(at.main);
    Read now = read(at.main, was);
    // (the same FileRead: it has not been read)
    EXPECT_EQ(now->deck.reads, was->deck.reads);

    // the same size and the same date
    const string cells = at.folder.file("sub/cells.inc");
    const fs::file_time_type date = fs::last_write_time(cells);
    at.folder.write("sub/cells.inc", replaced(kCells, "1k", "2k"));
    fs::last_write_time(cells, date);
    now = read(at.main, was);
    EXPECT_FALSE(is_kept(now, was, "cells.inc"));
    EXPECT_TRUE(is_kept(now, was, "main.sp"));

    // another file in its place, as an editor does it that writes a new one
    const string other = at.folder.write("new.inc", replaced(kCells, "1k", "3k")).string();
    fs::last_write_time(other, date);
    fs::rename(other, cells);
    const Read third = read(at.main, now);
    EXPECT_FALSE(is_kept(third, now, "cells.inc"));
    // and again with the text that is there: that is no change
    fs::rename(at.folder.write("new.inc", replaced(kCells, "1k", "3k")), cells);
    EXPECT_TRUE(is_same(read(at.main, third), third));
}

// A section of a library is a file of its own, which starts at a line of the library
TEST(ReadAgain, TheSectionsOfALibrary) {
    const Example at;
    at.folder.write("main.sp", replaced(kMain, "tt\n", "tt\n.lib 'models.lib' ff\n"));
    const Read was = read(at.main);
    at.folder.write("models.lib", replaced(kModels, "0.3", "0.2"));
    Read now = read(at.main, was);
    EXPECT_TRUE(is_kept(now, was, "models.lib", "tt"));
    EXPECT_FALSE(is_kept(now, was, "models.lib", "ff"));
    // one line more before the two
    at.folder.write("models.lib", "* models\n" + replaced(kModels, "0.3", "0.2"));
    const Read third = read(at.main, now);
    EXPECT_FALSE(is_kept(third, now, "models.lib", "tt"));
    EXPECT_FALSE(is_kept(third, now, "models.lib", "ff"));
    // a section goes away
    at.folder.write("models.lib", kModels.substr(0, kModels.find(".lib ff")));
    now = read(at.main, third);
    EXPECT_EQ(file_in(now, "models.lib", "ff"), nullptr);
}

TEST(ReadAgain, AnotherCorner) {
    const Example at;
    LoadOptions options = options_for(at.main);
    const Read was = read(options);
    options.lib_overrides = {{"models.lib", "tt", "FF"}};
    const Read fast = read(options, was);
    EXPECT_TRUE(is_kept(fast, was, "main.sp"));
    EXPECT_EQ(file_in(fast, "models.lib", "tt"), nullptr);
    EXPECT_NE(file_in(fast, "models.lib", "ff"), nullptr);
    options.lib_overrides = {};
    EXPECT_FALSE(is_same(read(options, fast), fast));
}

// --------------------------------------------- where an include line leads

// It is looked for at each read: a file can appear, go away, or be found in another folder
TEST(ReadAgain, WhereAnIncludeLineLeads) {
    const TempFolder folder;
    const string main = folder
                            .write("main.sp", "* deck\n.option search='far'\n.include 'sub/a.inc'\n"
                                              ".end\n")
                            .string();
    folder.write("sub/a.inc", ".include 'b.inc'\n");
    const Read none = read(main);
    EXPECT_EQ(none->deck.files.size(), 2u);
    folder.write("far/b.inc", "r1 a 0 1k\n");
    const Read far = read(main, none);
    EXPECT_TRUE(is_kept(far, none, "main.sp"));
    EXPECT_TRUE(is_kept(far, none, "a.inc"));
    EXPECT_NE(file_in(far, "far/b.inc"), nullptr);
    folder.write("b.inc",
                 "r1 a 0 2k\n"); // the folder of the netlist comes before the searched ones
    const Read near = read(main, far);
    EXPECT_EQ(file_in(near, "far/b.inc"), nullptr);
    folder.write("sub/b.inc", "r1 a 0 3k\n"); // and that of the file that has the line before it
    const Read beside = read(main, near);
    EXPECT_NE(file_in(beside, "sub/b.inc"), nullptr);
    fs::remove(folder.file("sub/b.inc"));
    fs::remove(folder.file("b.inc"));
    EXPECT_NE(file_in(read(main, beside), "far/b.inc"), nullptr);
}

// The folder of a version is a link, which then leads to another version
TEST(ReadAgain, AFolderThatIsALink) {
    const TempFolder folder;
    const string main = folder.write("main.sp", "* deck\n.include 'pdk/m.inc'\n.end\n").string();
    folder.write("v1/m.inc", "r1 a 0 1k\n");
    folder.write("v2/m.inc", "r1 a 0 2k\n");
    fs::last_write_time(folder.file("v2/m.inc"), fs::last_write_time(folder.file("v1/m.inc")));
    fs::create_directory_symlink(folder.file("v1"), folder.file("pdk"));
    wait_for_certain(folder);
    const Read was = read(main);
    fs::remove(folder.file("pdk"));
    fs::create_directory_symlink(folder.file("v2"), folder.file("pdk"));
    EXPECT_FALSE(is_kept(read(main, was), was, "m.inc"));
}

// A file has the path of the first line that includes it. The earlier deck keeps its own
TEST(ReadAgain, AnotherSpellingOfAPath) {
    const TempFolder folder;
    const string lines = ".include 'sub/../a.inc'\n.include 'a.inc'\n.end\n";
    const string main = folder.write("main.sp", "* deck\n" + lines).string();
    folder.write("a.inc", "r1 a 0 1k\n");
    folder.write("sub/b.inc", "r2 a 0 1k\n");
    const Read was = read(main);
    EXPECT_EQ(was->deck.files[1]->path, folder.file("sub/../a.inc"));
    folder.write("main.sp", "* deck\n.include 'a.inc'\n" + lines);
    const Read now = read(main, was);
    EXPECT_EQ(now->deck.files[1]->path, folder.file("a.inc"));
    EXPECT_EQ(was->deck.files[1]->path, folder.file("sub/../a.inc"));
}

// ------------------------------------------------- texts in place of files

// What an editor has open counts, and what is on the disk when it is closed: also when that is an
// empty file, or none
TEST(ReadAgain, TextsOfAnEditor) {
    const Example at;
    LoadOptions options = options_for(at.main);
    const auto open = [&](const string& path, const string& text) {
        options.texts = [=](const string& asked, spice::SuppliedText& given) {
            if (asked != path) return false;
            given.text = spice::decode_text(text);
            return true;
        };
    };
    const Read was = read(options);
    open(at.main, kMain);
    Read now = read(options, was);
    EXPECT_TRUE(is_same(now, was)); // (the same text as on the disk)
    open(at.main, replaced(kMain, "w=1u", "w=2u"));
    now = read(options, now);
    EXPECT_FALSE(is_kept(now, was, "main.sp"));
    EXPECT_TRUE(is_kept(now, was, "models.lib", "tt"));
    options.texts = nullptr;
    const Read closed = read(options, now);
    EXPECT_FALSE(is_kept(closed, now, "main.sp"));
    fs::remove(at.main);
    open(at.main, kMain); // (a file that is not on the disk, or not yet)
    now = read(options, closed);
    EXPECT_TRUE(is_kept(now, closed, "main.sp"));
    options.texts = nullptr;
    EXPECT_EQ(read(options, now), nullptr);
    at.folder.write("main.sp", "");
    EXPECT_FALSE(is_kept(read(options, now), now, "main.sp"));
}

// What the language server does with each letter that is typed
TEST(ReadAgain, TheDocumentOfAnEditor) {
    const Example at;
    using spice::language::LanguageDeck;
    const auto was = LanguageDeck::load({at.main, nullptr, nullptr});
    const auto typed = [&](const string& path, spice::SuppliedText& given) {
        if (path != at.main) return false;
        given.text = spice::decode_text(replaced(kMain, "w=1u", "w=12u"));
        return true;
    };
    const auto now = LanguageDeck::load({at.main, typed, was->parsed()});
    EXPECT_FALSE(is_kept(now->parsed(), was->parsed(), "main.sp"));
    EXPECT_TRUE(is_kept(now->parsed(), was->parsed(), "cells.inc"));
    EXPECT_TRUE(is_kept(now->parsed(), was->parsed(), "models.lib", "tt"));
}

// The netlist as it was: older texts in place of files
TEST(ReadAgain, StandIns) {
    const Example at;
    const string cells = at.folder.file("sub/cells.inc");
    const string older = at.folder.write("older.txt", replaced(kCells, "1k", "9k")).string();
    LoadOptions options = options_for(at.main);
    const Read now = read(options);
    options.stand_ins = {{cells, older}};
    const Read was = read(options, now);
    EXPECT_TRUE(is_kept(was, now, "main.sp"));
    EXPECT_TRUE(is_kept(was, now, "models.lib", "tt"));
    EXPECT_FALSE(is_kept(was, now, "cells.inc"));
    at.folder.write("older.txt", kCells); // (the same as now)
    EXPECT_TRUE(is_same(read(options, now), now));
    options.stand_ins = {};
    EXPECT_TRUE(is_kept(read(options, was), was, "main.sp"));
}

// ------------------------------------------------------ how a file is read

// `.end` ends a top file only, and only a top file has a title line: the same text is another file
TEST(ReadAgain, ATopFileThatIsIncluded) {
    const TempFolder folder;
    const string text = "r0 a 0 1k\nr1 a 0 1k\n.end\nr2 a 0 1k\n";
    const string one = folder.write("one.sp", text).string();
    const string two = folder.write("two.sp", "* two\n.include 'one.sp'\n").string();
    const Read was = read(one);
    const Read now = read(two, was);
    EXPECT_FALSE(is_kept(now, was, "one.sp"));
    EXPECT_FALSE(is_kept(read(one, now), now, "one.sp"));
    LoadOptions options = options_for(one);
    options.title_line = spice::TitleLine::No;
    EXPECT_FALSE(is_kept(read(options, was), was, "one.sp"));
}

// A file that could not be read is tried again. When it still cannot, nothing has changed
TEST(ReadAgain, AfterAnError) {
    const Example at;
    LoadOptions options = options_for(at.main);
    options.more = {at.folder.file("more.sp")};
    const Read was = read(options);
    EXPECT_TRUE(is_kept(read(options, was), was, "main.sp"));
    EXPECT_TRUE(is_same(read(options, was), was));
    fs::create_directory(at.folder.file("more.sp")); // (that is another error)
    EXPECT_FALSE(is_same(read(options, was), was));
    fs::remove(at.folder.file("more.sp"));
    at.folder.write("more.sp", "");
    const Read now = read(options, was);
    EXPECT_FALSE(is_kept(now, was, "more.sp"));
    EXPECT_TRUE(is_same(read(options, now), now));
}

// A file that somebody made after the look at the disk, and that is gone again
TEST(ReadAgain, AFileThatCameLate) {
    const TempFolder folder;
    spice::ParseOptions options;
    bool is_there = true;
    options.reader = [&](const string&, spice::SuppliedText& given) {
        given.text = spice::decode_text("* deck\nr1 a 0 1k\n");
        return is_there;
    };
    const spice::Deck was = spice::parse_deck({folder.file("main.sp")}, options);
    EXPECT_EQ(was.files.front()->root.order.size(), 1u);
    options.before = &was;
    is_there = false;
    const spice::Deck now = spice::parse_deck({folder.file("main.sp")}, options);
    EXPECT_TRUE(now.files.front()->root.order.empty());
    EXPECT_EQ(now.files.front()->root.diagnostics.size(), 1u);
}

// ------------------------------------------------ what belongs to the deck

// The netlist and its sections, each from files of its own
TEST(ReadAgain, FurtherFilesAndSections) {
    const Example at;
    LoadOptions options =
        options_for(at.folder.write("lib.sp", kModels + "x1 a 0 load\n").string());
    options.more = {at.folder.file("sub/cells.inc")};
    options.sections = {"tt", "ff"};
    const Read was = read(options);
    ASSERT_EQ(was->netlists.size(), 3u);
    EXPECT_EQ(was->netlists[0]->top.subckts.size(), 1u); // `load`, from the further file
    EXPECT_EQ(was->netlists[1]->top.models.size(), 1u);
    const Read now = read(options, was);
    EXPECT_TRUE(is_same(now, was));
    at.folder.write("sub/cells.inc", replaced(kCells, "1k", "2k"));
    const Read later = read(options, now);
    EXPECT_FALSE(is_same(later, now));
    EXPECT_TRUE(is_kept(later, now, "lib.sp", "tt"));
}

// The files live as long as the last deck that has them
TEST(ReadAgain, TheEarlierDeckCanGo) {
    const Example at;
    LoadError error;
    LoadOptions options = options_for(at.main);
    options.before = read(at.main);
    std::unique_ptr<Session> now = Session::load(options, error);
    ASSERT_NE(now, nullptr);
    const std::weak_ptr<const Parsed> was = options.before;
    options.before = nullptr;
    EXPECT_TRUE(was.expired()); // (a session does not hold it)
    EXPECT_EQ(told(now->parsed(), options, error), told(read(at.main), options, error));
}

// The parser reads a DSPF without its parasitic lines. When only these change, its text for the
// parser is the same, and the answers about them are new
TEST(ReadAgain, ParasiticLinesOfADspf) {
    const TempFolder folder;
    const string main =
        folder.write("main.sp", "* deck\n.include 'big.dspf'\nx1 a 0 big\n.end\n").string();
    const string dspf = "*|DSPF 1.5\n*|GROUND_NET VSS\n.SUBCKT big A VSS\n*|NET A 1e-15\n"
                        "*|P (A I 0 0 0)\nR1 A A:1 10\n.ENDS\n";
    folder.write("big.dspf", dspf);
    const auto resistance = [&](const Read& read) {
        LoadError error;
        const auto session = Session::of_parse(read, options_for(main), error);
        return session->with_dspf([](const spice::dspf::DspfFiles& files) {
            return files.included_files().front().read->blocks.front().net.r.sum;
        });
    };
    const Read was = read(main);
    EXPECT_EQ(resistance(was), 10);
    EXPECT_TRUE(read(main, was)->deck.files == was->deck.files);
    folder.write("big.dspf", replaced(dspf, "A:1 10", "A:1 25"));
    const Read now = read(main, was);
    EXPECT_TRUE(is_kept(now, was, "big.dspf"));
    EXPECT_FALSE(is_same(now, was));
    EXPECT_EQ(resistance(now), 25);
    EXPECT_EQ(now->deck.files[1]->path, folder.file("big.dspf"));
    // no DSPF any more
    folder.write("big.dspf", ".SUBCKT big A VSS\nR1 A VSS 10\n.ENDS\n");
    EXPECT_FALSE(is_kept(read(main, now), now, "big.dspf"));
}

// --------------------------------------------------- all decks of the tests

TEST(ReadAgain, EveryDeck) {
    for (const string& path : all_decks()) {
        SCOPED_TRACE(path);
        LoadError error;
        LoadOptions options = options_for(path);
        options.before = Session::parse(options, error);
        if (options.before == nullptr) continue;
        const Read now = Session::parse(options, error);
        ASSERT_NE(now, nullptr);
        EXPECT_TRUE(is_same(now, options.before));
        // (is the order of the include lines the one in which the parser finds them?)
        std::ostringstream was, is;
        tell(options.before->deck, was);
        tell(now->deck, is);
        EXPECT_EQ(is.str(), was.str());
    }
}

// ------------------------------------------- random netlists, random changes

namespace {

// A netlist of several files in several folders, which changes at random
class RandomDeck {
  public:
    explicit RandomDeck(std::uint32_t seed) : random_(seed) {
        for (const char* name : {"main.sp", "a.inc", "sub/a.inc", "sub/b.inc", "far/c.inc"}) {
            kinds_[name] = Kind::Netlist;
        }
        for (const char* name : {"m.lib", "far/m.lib"}) kinds_[name] = Kind::Library;
        kinds_["far/net.dspf"] = Kind::Dspf;
        for (const auto& one : kinds_) write(one.first);
        fs::create_directory_symlink(folder_.file("sub"), folder_.file("link"));
        options_.path = folder_.file("main.sp");
    }

    const TempFolder& folder() const { return folder_; }
    const LoadOptions& options() const { return options_; }

    // One of the ways to change what is read, in words
    string change() {
        const string name = any_file(), path = folder_.file(name);
        const bool is_there = fs::exists(path);
        switch (below(13)) {
        case 0: return "nothing";
        case 1: return write(name), "new text in " + name;
        case 2:
            if (!is_there) return write(name), name + " appears";
            fs::remove(path);
            return name + " goes away";
        case 3: { // the same size and the same date
            if (!is_there) return "nothing";
            string text = read_file(path);
            const fs::file_time_type date = fs::last_write_time(path);
            const std::size_t at = text.find_first_of("123456789", below(40));
            if (at != string::npos) text[at] = static_cast<char>('1' + below(9));
            folder_.write(name, text);
            fs::last_write_time(path, date);
            return "another number in " + name;
        }
        case 4:
            if (!is_there) return "nothing";
            folder_.write(name, "* one line more\n" + read_file(path));
            return "a line before " + name;
        case 5: { // as it is, but another file
            if (!is_there) return "nothing";
            fs::rename(folder_.write("new.txt", read_file(path)), path);
            return name + " is written again";
        }
        case 6: {
            const string other = any_file();
            if (!is_there || other == name || !fs::exists(folder_.file(other))) return "nothing";
            fs::rename(path, folder_.file("old.txt"));
            fs::rename(folder_.file(other), path);
            fs::rename(folder_.file("old.txt"), folder_.file(other));
            return name + " and " + other + " change places";
        }
        case 7: {
            const string to = below(2) == 0 ? "sub" : "far";
            fs::remove(folder_.file("link"));
            fs::create_directory_symlink(folder_.file(to), folder_.file("link"));
            return "the link leads to " + to;
        }
        case 8:
            options_.lib_overrides.clear();
            if (below(3) != 0) {
                options_.lib_overrides = {{below(2) == 0 ? "" : "m.lib", section(), section()}};
            }
            return "other corners";
        case 9:
            options_.title_line = static_cast<spice::TitleLine>(below(3));
            return "another title line";
        case 10: { // (an editor: it has the texts of several files)
            if (below(2) == 0)
                open_[path] = below(2) == 0 || !is_there ? text(name) : read_file(path);
            else
                open_.clear();
            options_.texts = nullptr;
            if (!open_.empty()) {
                options_.texts = [open = open_](const string& path, spice::SuppliedText& given) {
                    const auto found = open.find(fs::path(path).lexically_normal().string());
                    if (found == open.end()) return false;
                    given.text = spice::decode_text(found->second);
                    return true;
                };
            }
            return std::to_string(open_.size()) + " open texts";
        }
        case 11:
            options_.stand_ins.clear();
            if (below(3) != 0) {
                const string older = "older" + std::to_string(below(3)) + ".txt";
                options_.stand_ins = {{path, folder_.write(older, text(name)).string()}};
            }
            return std::to_string(options_.stand_ins.size()) + " older texts";
        default:
            options_.more.clear();
            options_.sections.clear();
            if (below(2) == 0) options_.more = {folder_.file(any_file())};
            if (below(2) == 0) options_.sections = {section()};
            return "other files beside the netlist";
        }
    }

    std::size_t below(std::size_t end) { return random_() % end; }

  private:
    enum class Kind { Netlist, Library, Dspf };

    string any_file() {
        auto one = kinds_.begin();
        std::advance(one, below(kinds_.size()));
        return one->first;
    }
    string section() { return below(3) == 0 ? "ff" : below(8) == 0 ? "none" : "tt"; }
    string number() { return std::to_string(1 + below(999)); }

    // A file as an include line names it
    string spelled() {
        string name = any_file(), last = fs::path(name).filename().string();
        switch (below(7)) {
        case 0: return folder_.file(name);
        case 1: return "sub/../" + name;
        case 2: return "link/" + last;
        case 3: return below(4) == 0 ? "none.inc" : last;
        case 4: return last;
        default: return name;
        }
    }

    void write(const string& name) { folder_.write(name, text(name)); }
    string text(const string& name) {
        if (below(12) == 0) return below(2) == 0 ? "" : string("\0\1\2binary\0", 10);
        switch (kinds_.at(name)) {
        case Kind::Netlist: break;
        case Kind::Library: {
            string text = below(2) == 0 ? "* library\n" : "";
            for (const char* section : {"tt", "ss", "FF"}) {
                text += string(".lib ") + section + "\n" + lines(below(3), false) + ".endl\n";
            }
            return text;
        }
        case Kind::Dspf:
            return "*|DSPF 1.5\n*|GROUND_NET VSS\n.SUBCKT net" + std::to_string(below(2)) +
                   " A VSS\n*|NET A 1e-15\n*|P (A I 0 0 0)\nR1 A A:1 " + number() +
                   "\nC1 A:1 VSS 1f\nM1 A A VSS VSS nch w=" + number() + "n l=1u\n.ENDS\n";
        }
        string text = name == "main.sp" ? "* title\n" : "";
        if (below(4) == 0) text += ".option search='far'\n";
        text += lines((name == "main.sp" ? 6 : 2) + below(6), true);
        if (below(3) == 0) text += ".end\n" + lines(1, false);
        return text;
    }
    string lines(std::size_t count, bool has_cells) {
        string text;
        for (std::size_t k = 0; k < count; ++k) {
            const string n = std::to_string(below(4));
            switch (below(12)) {
            case 0:
            case 1:
            case 2: text += ".include '" + spelled() + "'\n"; break;
            case 3: text += ".lib \"" + spelled() + "\" " + section() + "\n"; break;
            case 4: text += "x" + number() + " a 0 cell" + n + "\n"; break;
            case 5: text += "x" + number() + " a 0 net" + n + "\n"; break;
            case 6: text += ".param p" + n + "=" + number() + "\n"; break;
            case 7: text += ".model nch nmos level=1 vto=0." + number() + "\n"; break;
            case 8: text += "r" + number() + " a b \\\\\n " + number() + "\n"; break;
            case 9: text += "c" + number() + " a b 1p ; \xe9\n"; break;
            case 10: text += "m" + number() + " a b 0 0 nch w=" + number() + "n l=1u\n"; break;
            default:
                if (!has_cells) break;
                text += ".subckt cell" + n + " a b\n" + lines(1 + below(3), below(3) == 0);
                if (below(8) != 0) text += ".ends\n";
            }
        }
        return text;
    }

    std::mt19937 random_;
    TempFolder folder_;
    std::map<string, Kind> kinds_;  // by the names of the files
    std::map<string, string> open_; // the texts of an editor, by path
    LoadOptions options_;
};

} // namespace

// (with SPICE_SEEDS=5000 in the environment: so many, by hand)
TEST(ReadAgain, RandomChanges) {
    const char* given = std::getenv("SPICE_SEEDS");
    const std::uint32_t seeds = given != nullptr ? std::strtoul(given, nullptr, 10) : 60;
    constexpr int kChanges = 12;
    std::vector<std::unique_ptr<RandomDeck>> decks;
    for (std::uint32_t seed = 0; seed < seeds; ++seed) {
        decks.push_back(std::make_unique<RandomDeck>(seed));
    }
    for (const auto& deck : decks) wait_for_certain(deck->folder());
    std::size_t unread = 0, kept = 0, parsed = 0; // files of the later reads
    for (std::uint32_t seed = 0; seed < seeds; ++seed) {
        RandomDeck& deck = *decks[seed];
        SCOPED_TRACE("seed " + std::to_string(seed));
        std::vector<Read> reads{read(deck.options())};
        string changes;
        for (int k = 0; k < kChanges; ++k) {
            changes += deck.change() + "\n";
            SCOPED_TRACE(changes);
            const Read& before =
                reads[reads.size() - 1 - deck.below(std::min<std::size_t>(3, reads.size()))];
            Read now = read(deck.options(), before);
            if (HasFailure()) return;
            if (now == nullptr) continue;
            // (nothing has changed since)
            const Read still = read(deck.options(), now);
            EXPECT_NE(spice::changed(now->deck, still->deck), Changed::Yes);
            for (std::size_t f = 0; before != nullptr && f < now->deck.files.size(); ++f) {
                const auto& files = before->deck.files;
                const auto& how = before->deck.reads;
                const bool is_kept =
                    std::find(files.begin(), files.end(), now->deck.files[f]) != files.end();
                const bool is_unread =
                    is_kept && std::find(how.begin(), how.end(), now->deck.reads[f]) != how.end();
                ++(is_unread ? unread : is_kept ? kept : parsed);
            }
            reads.push_back(std::move(now));
        }
    }
    // (all three ways are in the test)
    EXPECT_GT(unread, seeds);
    EXPECT_GT(kept, seeds);
    EXPECT_GT(parsed, seeds);
}
