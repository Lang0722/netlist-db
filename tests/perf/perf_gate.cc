// The speed and memory gate of the queries. Release build only, run on
// purpose (not by ctest):
//
//     build/spice_perf
//
// The decks come from tests/perf/gen_big.py, for the DSPF gate from
// tests/perf/gen_dspf.py, and for the questions about signals from
// tests/perf/gen_extraction.py (python3), written once under build/perf. Peak
// memory is measured in a child process for each deck (`PerfGate.Child`),
// so that the decks do not share one peak.
#include <gtest/gtest.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iomanip>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

#include "peak_memory.h"
#include "query_kit.h"

using namespace query_kit;
using std::string;
using Clock = std::chrono::steady_clock;
namespace fs = std::filesystem;

namespace {

const char* const kChildEnv = "NETLIST_PERF_DECK";

double seconds_since(Clock::time_point start) {
    return std::chrono::duration<double>(Clock::now() - start).count();
}

double mb(std::uint64_t bytes) { return static_cast<double>(bytes) / 1e6; }

string fixed(double value, int digits) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(digits) << value;
    return out.str();
}

// `path` in single quotes, for the shell
string quoted(const string& path) { return "'" + path + "'"; }

// The path under build/perf named `stem`, a hash of the script `script` (so
// that an edit of the script makes new decks) and `extension`; the shell
// command `command(part)` writes it under a temporary name first, so that a
// run stopped while it writes leaves no cut deck. Empty, with a test
// failure, when the command fails.
string generated(const string& script, const string& stem, const string& extension,
                 const std::function<string(const string&)>& command) {
    const string text = read_file(script);
    std::ostringstream name;
    name << stem << "_" << std::hex << std::setw(16) << std::setfill('0')
         << std::hash<string>()(text) << extension;
    std::error_code ec;
    fs::create_directories(SPICE_PERF_DIR, ec);
    const string path = string(SPICE_PERF_DIR) + "/" + name.str();
    if (fs::exists(path, ec)) return path;
    const string part = path + ".part";
    fs::remove_all(part, ec);
    if (std::system(command(part).c_str()) != 0) {
        ADD_FAILURE() << script << " failed";
        return "";
    }
    fs::rename(part, path, ec);
    if (ec) ADD_FAILURE() << "rename " << part << ": " << ec.message();
    return path;
}

// The deck of gen_big.py with `levels` more levels of groups (`unused`: the
// top calls the cells, not the groups)
string big_deck(int levels, bool unused) {
    const string script = repo("tests/perf/gen_big.py");
    const string stem = "big_l" + std::to_string(levels) + (unused ? "u" : "");
    return generated(script, stem, ".sp", [&](const string& part) {
        return "python3 " + quoted(script) + " " + quoted(part) + " --levels " +
               std::to_string(levels) + (unused ? " --unused" : "");
    });
}

// The folder of the decks of gen_dspf.py with `nets` nets and `parasitics`
// parasitic elements per net (`post.sp` includes the DSPF, `pre.sp`
// back-annotates it)
string dspf_decks(int nets, int parasitics) {
    const string script = repo("tests/perf/gen_dspf.py");
    const string stem = "dspf_" + std::to_string(nets) + "_" + std::to_string(parasitics);
    return generated(script, stem, "", [&](const string& part) {
        return "python3 " + quoted(script) + " " + std::to_string(nets) + " " +
               std::to_string(parasitics) + " " + quoted(part);
    });
}

// The path of this executable
string self_path() {
#ifdef __APPLE__
    char buffer[4096];
    std::uint32_t size = sizeof buffer;
    return _NSGetExecutablePath(buffer, &size) == 0 ? string(buffer) : string();
#else
    std::error_code ec;
    return fs::read_symlink("/proc/self/exe", ec).string();
#endif
}

// Loads `path` in a child process; its peak RSS in bytes (0, with a test
// failure, when the child gives none)
std::uint64_t child_rss(const string& path) {
    const string command = string(kChildEnv) + "=" + quoted(path) + " " + quoted(self_path()) +
                           " --gtest_filter=PerfGate.Child";
    FILE* out = popen(command.c_str(), "r");
    if (out == nullptr) {
        ADD_FAILURE() << "cannot run " << command;
        return 0;
    }
    string text;
    char buffer[4096];
    for (std::size_t n; (n = std::fread(buffer, 1, sizeof buffer, out)) > 0;)
        text.append(buffer, n);
    pclose(out);
    const std::size_t at = text.find("PERF_RSS ");
    if (at == string::npos) {
        ADD_FAILURE() << "no PERF_RSS line: " << text;
        return 0;
    }
    return std::strtoull(text.c_str() + at + 9, nullptr, 10);
}

// A model card with 80 expressions, which no card with another `number` has
string model_card(const string& name, int number) {
    string card = ".model " + name + " nmos level=54";
    for (int p = 0; p < 80; ++p) {
        card += (p % 8 == 0 ? "\n+ p" : " p") + std::to_string(p) + "='" +
                std::to_string(80 * number + p) + "e-9+d*1.5e-3'";
    }
    return card + "\n";
}

bool release_build() {
#ifdef NDEBUG
    return true;
#else
    ADD_FAILURE() << "the perf gate runs in a release build";
    return false;
#endif
}

} // namespace

// The child of `child_rss`: loads the deck of NETLIST_PERF_DECK
TEST(PerfGate, Child) {
    const char* path = std::getenv(kChildEnv);
    if (path == nullptr) GTEST_SKIP() << "run by the other tests";
    const Net net = load(path);
    EXPECT_TRUE(net.summary().has_expanded);
    std::printf("PERF_RSS %llu\n", static_cast<unsigned long long>(peak_memory()));
}

// The memory of a DSPF does not grow with its parasitic lines: two files
// with the same 50,000 nets, records and devices, with 8 and with 80
// parasitic elements per net (about 25 MB and 170 MB), included and
// back-annotated. The sizes are modest on purpose: the gate compares the two
// counts, it does not need a big file, and even a loader that holds the
// whole file (about 10x its size, as before the stream) stays under 2 GB, so
// the gate is safe on a small machine.
//
// The gate bounds the memory that the extra parasitic lines cost by the size
// of those lines: less than a quarter of the extra bytes of the file may show
// in the peak. The loader that held the whole file took 5 to 10 times those
// bytes. A ratio of the two peaks is not the test: the peaks are small here,
// and the constant cost of the reader's buffers moves it by 5 to 18%.
TEST(PerfGate, Dspf) {
    if (!release_build()) return;
    const string few = dspf_decks(50000, 8);
    const string many = dspf_decks(50000, 80);
    ASSERT_FALSE(few.empty() || many.empty());
    const auto size = [](const string& dir) {
        std::error_code ec;
        return static_cast<std::uint64_t>(fs::file_size(dir + "/big.dspf", ec));
    };
    std::vector<string> report;
    for (const string deck : {"post.sp", "pre.sp"}) {
        // (nothing is loaded here: a child keeps the peak of this process
        // across its exec on Linux, so this one must stay small)
        ASSERT_GT(size(many), 5 * size(few)) << "the files differ in their parasitics";
        const std::uint64_t rss_a = child_rss(few + "/" + deck);
        const std::uint64_t rss_b = child_rss(many + "/" + deck);
        report.push_back(deck + ": 8 per net " + fixed(mb(rss_a), 0) + " MB, 80 per net " +
                         fixed(mb(rss_b), 0) + " MB (" +
                         fixed(static_cast<double>(rss_b) / static_cast<double>(rss_a), 2) + "x)");
        const std::uint64_t extra_text = size(many) - size(few);
        const std::uint64_t grown = rss_b > rss_a ? rss_b - rss_a : 0;
        EXPECT_LT(4 * grown, extra_text)
            << deck << ": memory grows with the parasitic lines: " << rss_a << " -> " << rss_b
            << " for " << extra_text << " more bytes of text";
    }
    std::printf("PERF DSPF peak RSS %s\n", joined(report).c_str());
}

// The physical view of a large net: the first page of the net of a block of
// 200,000 parasitic elements (the file of gen_dspf.py with 4 nets, 32 MB;
// the view lists 300,003 pins). The view reads the block again and looks up
// the statement of each of its parasitic lines; a lookup that searched the
// block from its start made it quadratic (20 s where the gate allows 3 s,
// and about 8 minutes for a block of a million lines).
TEST(PerfGate, PhysicalView) {
    if (!release_build()) return;
    const string dir = dspf_decks(4, 200000);
    ASSERT_FALSE(dir.empty());
    const Net net = load(dir + "/post.sp");
    const Clock::time_point start = Clock::now();
    const NetInfo info = net.net_info("xtop", "n0", NetView::Physical, Page()).get();
    const double took = seconds_since(start);
    EXPECT_EQ(info.total, 300003u);
    std::printf("PERF physical view of a net of 200,000 parasitics %.3f s\n", took);
    EXPECT_LT(took, 3.0) << "physical view";
}

TEST(PerfGate, Answers) {
    if (!release_build()) return;
    const string base = big_deck(0, false);
    const string ten = big_deck(1, false);
    const string deep = big_deck(2, false);
    const string control = big_deck(2, true);
    Clock::time_point start = Clock::now();
    const Net net = load(base);
    const double load_s = seconds_since(start);
    const Summary s = net.summary();
    EXPECT_EQ(opt(s.has_expanded, s.expanded_instances), 10000u);
    std::uint64_t devices = 0;
    for (const auto& [type, count] : s.expanded_devices) devices += count;
    EXPECT_EQ(devices, 1020000u);
    // each answer twice: the first question of the load (cold), then again
    struct Timed {
        const char* what;
        double cold = 0;
        double warm = 0;
    };
    std::vector<Timed> answers;
    const auto twice = [&](const char* what, const std::function<void()>& ask) {
        Timed t{what};
        start = Clock::now();
        ask();
        t.cold = seconds_since(start);
        start = Clock::now();
        ask();
        t.warm = seconds_since(start);
        answers.push_back(t);
    };
    const Page page;
    twice("list_subckts",
          [&] { EXPECT_EQ(net.list_subckts("", SubcktSort::Copies, page).get().total, 1000u); });
    twice("devices, from the middle on", [&] {
        const Devices middle = net.devices("", "", page_after(50, "510000")).get();
        EXPECT_EQ(middle.devices.total, 1020000u);
        EXPECT_EQ(middle.devices.items.size(), 50u);
    });
    twice("devices of a kind", [&] {
        const Devices last = net.devices("", "resistor", page_after(50, "339999")).get();
        EXPECT_EQ(last.devices.items.size(), 1u);
    });
    twice("element_info", [&] { EXPECT_TRUE(net.element_info("x5_3.m7").ok); });
    twice("resolve_element", [&] {
        // parhier GLOBAL (the default): the top-level `.param wn=1u` wins
        // over the `X` line's `wn=2u`
        const ElementParams ep = net.resolve_element("x5_3.m7").get();
        ASSERT_TRUE(has_named(ep.params, "w"));
        const std::optional<double> w = value_of(named(ep.params, "w"));
        EXPECT_TRUE(w && std::abs(*w - 1e-6) < 1e-12);
    });
    twice("resolve_model",
          [&] { EXPECT_TRUE(net.resolve_model("x5_3.m7", {}, page).get().has_card); });
    twice("net_info",
          [&] { EXPECT_EQ(net.net_info("x5_3", "n4", NetView::Logical, page).get().total, 3u); });
    const std::uint64_t base_rss = child_rss(base);
    const std::uint64_t ten_rss = child_rss(ten);
    const std::uint64_t deep_rss = child_rss(deep);
    const std::uint64_t control_rss = child_rss(control);
    for (const auto& [path, instances] : std::vector<std::pair<string, std::uint64_t>>{
             {ten, 110000}, {deep, 1110000}, {control, 10000}}) {
        const Summary other = load(path).summary();
        EXPECT_EQ(opt(other.has_expanded, other.expanded_instances), instances) << path;
    }
    std::vector<string> times;
    for (const Timed& t : answers) {
        times.push_back(string(t.what) + " " + fixed(t.cold * 1e3, 3) + " ms, again " +
                        fixed(t.warm * 1e3, 3) + " ms");
    }
    const auto ratio = [](std::uint64_t a, std::uint64_t b) {
        return fixed(static_cast<double>(a) / static_cast<double>(b), 2);
    };
    std::printf("PERF load %.3f s; %s; peak RSS base %s MB, 10x instances %s MB (%sx); 111x "
                "instances %s MB vs the same lines unused %s MB (%sx)\n",
                load_s, joined(times).c_str(), fixed(mb(base_rss), 0).c_str(),
                fixed(mb(ten_rss), 0).c_str(), ratio(ten_rss, base_rss).c_str(),
                fixed(mb(deep_rss), 0).c_str(), fixed(mb(control_rss), 0).c_str(),
                ratio(deep_rss, control_rss).c_str());
    EXPECT_LT(load_s, 1.0) << "load";
    for (const Timed& t : answers) {
        EXPECT_LT(t.cold, 0.010) << t.what;
        EXPECT_LT(t.warm, 0.010) << t.what << " again";
    }
    // one more level (10x the instances, about 10% more lines) needs less
    // than 1.3x the memory
    EXPECT_LT(static_cast<double>(ten_rss), 1.3 * static_cast<double>(base_rss))
        << "memory scales with the expanded count: " << base_rss << " -> " << ten_rss;
    // the same lines with 1.1M expanded instances and with 10,000: the memory
    // is the memory of the lines
    EXPECT_LT(static_cast<double>(deep_rss), 1.1 * static_cast<double>(control_rss))
        << "memory scales with the expanded count: " << control_rss << " -> " << deep_rss;
}

// The questions about signals. Each answers in < 1 s on 80,000 transistors in one level: a row of
// 5,000 registers, where what a latch drives depends on all the latches before it. A search that
// starts again at each latch goes back to the first one each time. The same on a netlist after the
// layout: 20,000 transistors with 112,000 resistors, and X lines with thousands of pins on one net.
TEST(PerfGate, Signals) {
    if (!release_build()) return;
    constexpr int kRegisters = 5000;
    string text = "* row\n.global vdd\n.model nch nmos level=1\n.model pch pmos level=1\n"
                  "vdd vdd 0 1\nvck ck 0 0\nvcn cn 0 1\nvd d 0 1\n";
    // Two transistors with their drains on `out`
    const auto add = [&text](const string& name, const string& out, const string& n_gate,
                             const string& p_gate, const string& n_source, const string& p_source) {
        text += "mn" + name + " " + out + " " + n_gate + " " + n_source + " 0 nch\n" + "mp" + name +
                " " + out + " " + p_gate + " " + p_source + " vdd pch\n";
    };
    for (int k = 0; k < kRegisters; ++k) {
        string in = k == 0 ? "d" : "q" + std::to_string(k - 1);
        for (const string latch : {"m", "q"}) { // (its switches, and two inverters)
            const string n = std::to_string(k), state = latch + "i" + n;
            const string on = latch == "m" ? "cn" : "ck", off = latch == "m" ? "ck" : "cn";
            add(latch + "a" + n, state, on, off, in, in);
            add(latch + "b" + n, latch + n, state, state, "0", "vdd");
            add(latch + "c" + n, latch + "f" + n, latch + n, latch + n, "0", "vdd");
            add(latch + "d" + n, state, off, on, latch + "f" + n, latch + "f" + n);
            in = latch + n;
        }
    }
    TempFolder folder;
    const Net net = load(write_deck(folder, "row", {{"row.sp", text}}));
    std::vector<string> times;
    const auto timed = [&](const string& what, const std::function<void()>& ask) {
        const Clock::time_point start = Clock::now();
        ask();
        const double took = seconds_since(start);
        times.push_back(what + " " + fixed(took, 3) + " s");
        EXPECT_LT(took, 1.0) << what;
    };
    const Page page;
    SignalTraceOptions forward;
    forward.direction = SignalDir::Forward;
    timed("the first question (net_summary)",
          [&] { EXPECT_EQ(net.net_summary("", "vdd", page).get().pins, 12u * kRegisters + 1); });
    timed("trace_signal of the clock", [&] {
        const SignalTraceInfo trace = net.trace_signal("", "ck", forward, page).get();
        EXPECT_EQ(trace.all_steps, 2u * kRegisters);
        EXPECT_FALSE(trace.truncated);
    });
    timed("trace_signal back through all registers", [&] {
        SignalTraceOptions through;
        through.has_depth = through.through_registers = true;
        through.depth = 3 * kRegisters;
        const string last = "q" + std::to_string(kRegisters - 1);
        EXPECT_EQ(net.trace_signal("", last, through, page).get().all_steps, 2u * kRegisters);
    });
    timed("level_info",
          [&] { EXPECT_EQ(net.level_info("", page).get().all_lines, 16u * kRegisters + 4); });
    timed("devices on a net", [&] {
        const Devices found = net.devices("", "", page, {"g=ck"}).get();
        EXPECT_EQ(found.devices.total, 4u * kRegisters);
    });
    const string script = repo("tests/perf/gen_extraction.py");
    const string path = generated(script, "extraction_1000", ".sp", [&](const string& part) {
        return "python3 " + quoted(script) + " 1000 " + quoted(part);
    });
    ASSERT_FALSE(path.empty());
    const Net extracted = load(path);
    timed("after the layout: the first question",
          [&] { EXPECT_EQ(extracted.net_summary("", "vdd", page).get().pins, 24002u); });
    timed("trace_signal of the clock there", [&] {
        EXPECT_EQ(extracted.trace_signal("", "clk", forward, page).get().all_steps, 4000u);
    });
    timed("level_info there",
          [&] { EXPECT_EQ(extracted.level_info("x1", page).get().all_lines, 20000u); });
    std::printf("PERF signals: %s\n", joined(times).c_str());
}

// The 1,000-cell x 102-device x 10-instance deck: one `resolve_element`
// answers in < 10 ms
TEST(PerfGate, ResolveElementBigDeck) {
    if (!release_build()) return;
    const Net net = load(big_deck(0, false));
    const Clock::time_point start = Clock::now();
    const ElementParams ep = net.resolve_element("x5_3.m7").get();
    const double took = seconds_since(start);
    std::printf("PERF resolve_element(\"x5_3.m7\") %.3f ms\n", took * 1e3);
    // GLOBAL: the top-level `.param wn=1u` beats the `X` override
    ASSERT_TRUE(has_named(ep.params, "w"));
    EXPECT_EQ(value_of(named(ep.params, "w")), 1e-6);
    EXPECT_LT(took, 0.010);
}

// 40,000 `.lib` lines: definitions with no `.endl` (each one searched to the
// end of the file again: 25 s), and calls of 40,000 sections of one library
// (each call walked every section line: 2 s). Each loads in < 1 s.
TEST(PerfGate, LibLines) {
    if (!release_build()) return;
    string open = "* open\n", calls = "* calls\n", library;
    for (int k = 0; k < 40000; ++k) {
        const string n = std::to_string(k);
        open += ".lib s" + n + "\nr" + n + " a b 1\n";
        calls += ".lib 'lib.l' s" + n + "\n";
        library += ".lib s" + n + "\nr" + n + " a b 1\n.endl\n";
    }
    TempFolder folder;
    const string open_deck = write_deck(folder, "open", {{"a.sp", open}});
    const string calls_deck = write_deck(folder, "calls", {{"b.sp", calls}, {"lib.l", library}});
    for (const auto& [name, deck] : Files{{"open", open_deck}, {"calls", calls_deck}}) {
        const Clock::time_point start = Clock::now();
        const Net net = load(deck);
        const double took = seconds_since(start);
        std::printf("PERF load of 40,000 `.lib` lines (%s) %.3f s\n", name.c_str(), took);
        EXPECT_LT(took, 1.0) << name;
    }
}

// A netlist of a few lines with 30 MB of model cards, read again after a change of one line (docs/
// ARCHITECTURE.md, "How a deck is read again"). The cards are not parsed again: their text is
// compared, and not even read when nobody can have written it since.
TEST(PerfGate, ReadAgain) {
    if (!release_build()) return;
    string cards = ".lib tt\n";
    for (int k = 0; cards.size() < 30'000'000; ++k) cards += model_card("n" + std::to_string(k), k);
    cards += ".endl\n";
    const auto netlist = [](const string& width) {
        return "* deck\n.lib 'models.lib' tt\n.param d=0\nm1 a b 0 0 n7 l=1u w=" + width +
               "\nv1 a 0 1\n.end\n";
    };
    TempFolder folder;
    LoadOptions options = options_for(
        write_deck(folder, "deck", {{"main.sp", netlist("1u")}, {"models.lib", cards}}));
    const auto timed = [&](double& took) {
        LoadError error;
        const Clock::time_point start = Clock::now();
        options.before = Session::parse(options, error);
        took = seconds_since(start);
        ASSERT_NE(options.before, nullptr) << error.message;
        EXPECT_EQ(options.before->deck.files.size(), 2u);
    };
    double first = 0, compared = 0, unread = 0;
    timed(first);
    folder.write("deck/main.sp", netlist("2u"));
    timed(compared); // (the cards were written just now, too)
    std::this_thread::sleep_for(std::chrono::milliseconds(2100));
    timed(unread); // (that is the first time that the stamp of the cards is a certain one)
    folder.write("deck/main.sp", netlist("3u"));
    timed(unread);
    std::printf("PERF a netlist with 30 MB of model cards: read %.3f s, again with each text "
                "compared %.3f s, with the cards not read %.3f s\n",
                first, compared, unread);
    EXPECT_LT(compared, first / 2);
    EXPECT_LT(unread, first / 10);
}

// A transistor of a PDK is a subckt with dozens of cards, and a netlist uses a few of them. Whether
// the cards of one that nobody uses read its parameters is known from the first value that does:
// each of these 256,000 expressions was parsed for it, which took 0.3 s.
TEST(PerfGate, CardsOfUnusedCells) {
    if (!release_build()) return;
    string text = "* deck\nr1 a 0 1\n";
    for (int cell = 0; cell < 50; ++cell) {
        text += ".subckt n" + std::to_string(cell) + " d g s b l=1u w=1u\n.param d='l/w'\n" +
                "m1 d g s b nch l=l w=w\n";
        for (int k = 0; k < 64; ++k) text += model_card("nch." + std::to_string(k), 64 * cell + k);
        text += ".ends\n";
    }
    TempFolder folder;
    const Net net = load(write_deck(folder, "deck", {{"main.sp", text + ".end\n"}}));
    const Clock::time_point start = Clock::now();
    EXPECT_EQ(net.list_subckts("", SubcktSort::Copies, Page()).get().total, 50u);
    const double took = seconds_since(start);
    std::printf("PERF the circuit with 50 unused cells of 64 cards each %.3f ms\n", took * 1e3);
    EXPECT_LT(took, 0.020);
}
