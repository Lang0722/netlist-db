// How much stack the program needs at worst. The language server evaluates on
// threads that the system gives 512 KB (macOS), and a program that uses the
// library can call it from a small stack too, so no deck may need more than a
// part of that. The numbers are those of the optimized build.
#include <gtest/gtest.h>

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define SPICE_BIG_FRAMES
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define SPICE_BIG_FRAMES
#endif
#endif

#if defined(NDEBUG) && !defined(SPICE_BIG_FRAMES) && !defined(_WIN32)

#include <pthread.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>

#include "hier/instance.h"
#include "language/deck.h"
#include "query/session.h"
#include "spice/circuit.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "temp_folder.h"

namespace spice {
namespace {

constexpr std::size_t kSmallStack = 512 * 1024;
// (the rest is for the caller, and for a compiler with larger frames)
constexpr std::size_t kLimit = kSmallStack * 3 / 4;

void* run(void* work) {
    (*static_cast<std::function<void()>*>(work))();
    return nullptr;
}

// The bytes of stack that `work` uses: those that it changes on a thread whose
// stack was filled before.
std::size_t stack_used(std::function<void()> work) {
    constexpr std::size_t kSize = std::size_t{16} << 20;
    constexpr int kFill = 0xA5;
    void* memory = nullptr;
    if (posix_memalign(&memory, 65536, kSize) != 0) return 0;
    std::memset(memory, kFill, kSize);
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstack(&attributes, memory, kSize);
    pthread_t thread;
    if (pthread_create(&thread, &attributes, run, &work) != 0) return 0;
    pthread_join(thread, nullptr);
    pthread_attr_destroy(&attributes);
    const auto* bytes = static_cast<const unsigned char*>(memory);
    std::size_t untouched = 0;
    while (untouched < kSize && bytes[untouched] == kFill) ++untouched;
    std::free(memory);
    return kSize - untouched;
}

std::string times(int n, const std::string& text) {
    std::string all;
    for (int k = 0; k < n; ++k) all += text;
    return all;
}

// `inner` inside `n` calls of a built-in function: what takes the most stack
// for each step that the limits count
std::string in_calls(int n, const std::string& inner) {
    return times(n, "max(0,") + inner + times(n, ")");
}

// The parameter `p0` at the bottom of as many levels as a walk goes down:
// names that read names, then `calls` calls inside each other, then the parse
// of an expression with as many parentheses as it can have, each the last
// operand of all the operators. The calls come once more in a value that only a
// simulation knows.
std::string worst_deck(int calls) {
    std::string text = "* t\n.option parhier=local\n.model n nmos level=54\n";
    const int depth = static_cast<int>(kMaxHierarchyDepth) - 1;
    for (int k = 0; k < depth; ++k) {
        text += ".subckt s" + std::to_string(k) + " a w=1\nX1 a s" + std::to_string(k + 1) +
                " w='w'\n.ends\n";
    }
    text += ".subckt s" + std::to_string(depth) + " a w=1\n";
    const int names = 20;
    for (int k = 0; k < names; ++k) {
        text += ".param p" + std::to_string(k) + "='" +
                in_calls(40, "p" + std::to_string(k + 1)) + "'\n";
    }
    text += ".param p" + std::to_string(names) + "='f0(w)'\n";
    for (int k = 0; k < calls; ++k) {
        text += ".param f" + std::to_string(k) + "(x)='" +
                in_calls(8, "f" + std::to_string(k + 1) + "(x)") + "'\n";
    }
    text += ".param f" + std::to_string(calls) + "(x)='" + times(48, "(0||1&&1==1<1+1*") + "x" +
            times(48, ")") + "'\n";
    text += "R1 a 0 p0\nR2 a 0 'f0(v(a))'\nM1 a a 0 0 n l=p0 w=1u\n";
    return text + ".ends\nX0 1 s0\nV1 1 0 1\n.end\n";
}

TEST(Stack, TheWorstDeckNeedsAPartOfASmallStack) {
    TempFolder folder;
    std::size_t most = 0;
    int values = 0; // the decks in which `p0` has a value
    for (int calls = 30; calls <= 64; ++calls) {
        const std::string path = folder.write("deck.sp", worst_deck(calls)).string();
        const Deck deck = parse_deck({path});
        const Netlist netlist = build_netlist(deck);
        Circuit circuit;
        most = std::max(most, stack_used([&] { elaborate(netlist, ElabOptions(), circuit); }));
        EXPECT_EQ(circuit.instance_count(), kMaxHierarchyDepth + 1);
        if (circuit.errors == 0) ++values;
        language::DeckOptions options;
        options.path = path;
        const auto edited = language::LanguageDeck::load(options);
        most = std::max(most, stack_used([&] { edited->evaluate(); }));
    }
    EXPECT_LT(most, kLimit);
    // (the calls reach the limit)
    EXPECT_GT(values, 0);
    EXPECT_LT(values, 35);
}

// The longest chain of includes that is followed, the first ones each in a
// `.subckt` body of the one before. One file is not found, so the loader looks
// for `.option search` lines along the chain.
TEST(Stack, TheLongestChainOfIncludesNeedsAPartOfASmallStack) {
    constexpr std::size_t kBodies = 200;
    TempFolder folder;
    for (std::size_t k = 0; k <= kMaxIncludeDepth; ++k) {
        const std::string n = std::to_string(k);
        std::string text = "r" + n + " a 0 1\n.include 'f" + std::to_string(k + 1) + ".inc'\n";
        if (k < kBodies) text = ".subckt s" + n + " a\n" + text + ".ends\n";
        folder.write("f" + n + ".inc", text);
    }
    query::LoadOptions options;
    options.path = folder.write("deck.sp", "* t\n.include 'f0.inc'\n").string();
    query::LoadError error;
    std::unique_ptr<query::Session> session;
    EXPECT_LT(stack_used([&] { session = query::Session::load(options, error); }), kLimit);
    ASSERT_NE(session, nullptr) << error.message;
    const Level* level = &session->netlist().top;
    for (std::size_t k = 0; k < kBodies; ++k) {
        ASSERT_EQ(level->subckts.size(), 1u);
        level = &level->subckts[0].body;
    }
    // the last body has the lines of the other files, up to the limit (the top
    // file is the first of the chain)
    EXPECT_EQ(level->elements.size(), kMaxIncludeDepth - kBodies);
}

// The search for `.option search` lines goes into the bodies of each file too.
TEST(Stack, IncludesInNestedBodiesNeedAPartOfASmallStack) {
    TempFolder folder;
    std::string open, close;
    for (std::size_t k = 0; k < 100; ++k) {
        open += ".subckt s" + std::to_string(k) + " a\n";
        close += ".ends\n";
    }
    for (std::size_t k = 0; k < 100; ++k) { // (the last file is not there)
        const std::string next = ".include 'f" + std::to_string(k + 1) + ".inc'\n";
        folder.write("f" + std::to_string(k) + ".inc", open + next + close);
    }
    const std::string path = folder.write("deck.sp", "* t\n.include 'f0.inc'\n").string();
    EXPECT_LT(stack_used([&] { parse_deck({path}); }), kLimit);
}

} // namespace
} // namespace spice

#endif
