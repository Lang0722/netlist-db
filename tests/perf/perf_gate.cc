// The speed and memory gate of the queries. Release build only, run on
// purpose (not by ctest):
//
//     build/spice_perf
//
// The decks come from tests/perf/gen_big.py and, for the DSPF gate,
// tests/perf/gen_dspf.py (python3), written once under build/perf. Peak
// memory is measured in a child process for each deck (`PerfGate.Child`),
// so that the decks do not share one peak.
#include <gtest/gtest.h>
#include <sys/resource.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iomanip>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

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

// The peak resident memory of this process, in bytes
std::uint64_t peak_rss() {
    rusage usage{};
    EXPECT_EQ(getrusage(RUSAGE_SELF, &usage), 0);
    const auto max = static_cast<std::uint64_t>(usage.ru_maxrss);
#ifdef __APPLE__
    return max; // bytes
#else
    return max * 1024; // KiB
#endif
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
    std::printf("PERF_RSS %llu\n", static_cast<unsigned long long>(peak_rss()));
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
    for (const TypeTotal& t : s.expanded_devices)
        devices += t.count;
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

// The 1,000-cell x 102-device x 10-instance deck: one `resolve_element`
// answers in < 10 ms
TEST(PerfGate, ResolveElementBigDeck) {
    if (!release_build()) return;
    string s = "* big deck\n.param l=0.1u wn=1u\n.model nch nmos level=1\n"
               ".model pch pmos level=1\n";
    for (int k = 0; k < 1000; ++k) {
        const string cell = "cell" + std::to_string(k);
        s += ".subckt " + cell + " a y vdd vss wn=1u\n";
        for (int j = 0; j < 34; ++j) {
            const string n = std::to_string(j);
            const string v = std::to_string(j + 1);
            s += "M" + n + " n" + n + " a vss vss nch W=wn L=l\n";
            s += "R" + n + " n" + n + " y " + v + "k\n";
            s += "C" + n + " n" + n + " vss " + v + "p\n";
        }
        s += ".ends " + cell + "\n";
    }
    for (int k = 0; k < 1000; ++k) {
        for (int t = 0; t < 10; ++t) {
            const string ks = std::to_string(k);
            s += "X" + ks + "_" + std::to_string(t) + " a" + ks + " y" + std::to_string(t) +
                 " vdd 0 cell" + ks + " wn=2u\n";
        }
    }
    s += ".op\n.end\n";
    TempFolder folder;
    const Net net = load_text(folder, "big", s);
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
