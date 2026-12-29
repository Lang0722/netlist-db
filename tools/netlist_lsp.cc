// netlist-lsp
// netlist-lsp split FILE [--bytes N] [--lines N] [--replace]
//
// The language server for HSPICE netlists on standard input and output; or,
// as `netlist-lsp split`, the copy of a long file in parts (lsp/split.h).
#include <array>
#include <cerrno>
#include <cstddef>
#include <iostream>
#include <istream>
#include <streambuf>
#include <string>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#endif

#include "lsp/session.h"
#include "lsp/split.h"

namespace {

// The standard input, in blocks. (`std::cin` of libc++ reads each character
// with a call of its own: five seconds for a text of 160 MB)
class Input : public std::streambuf {
  protected:
    int_type underflow() override {
        std::ptrdiff_t size = 0;
        do {
#ifdef _WIN32
            size = _read(0, block_.data(), static_cast<unsigned>(block_.size()));
#else
            size = read(0, block_.data(), block_.size());
#endif
        } while (size < 0 && errno == EINTR);
        if (size <= 0) return traits_type::eof();
        setg(block_.data(), block_.data(), block_.data() + size);
        return traits_type::to_int_type(block_.front());
    }

  private:
    std::array<char, 1 << 16> block_{};
};

} // namespace

int main(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
    if (!args.empty() && args[0] == "split") {
        std::string out;
        bool done = spice::lsp::split_command({args.begin() + 1, args.end()}, out);
        (done ? std::cout : std::cerr) << out << (done ? "" : "\n");
        return done ? 0 : 1;
    }
#ifdef _WIN32
    // (the lengths of the messages count the bytes as they are sent)
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    std::ios::sync_with_stdio(false);
    Input input;
    std::istream messages(&input);
    spice::lsp::Session session;
    session.run(messages, std::cout);
    // (after `exit` the thread that reads the input can still wait in a read
    // of it, and it needs `input` when that returns: the process ends at once)
    std::cout.flush();
    std::_Exit(0);
}
