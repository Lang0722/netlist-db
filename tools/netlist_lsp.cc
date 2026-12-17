// netlist-lsp
// netlist-lsp split FILE [--bytes N] [--lines N] [--replace]
//
// The language server for HSPICE netlists on standard input and output; or,
// as `netlist-lsp split`, the copy of a long file in parts (lsp/split.h).
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "lsp/session.h"
#include "lsp/split.h"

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
    spice::lsp::Session session;
    session.run(std::cin, std::cout);
    // (after `exit` the thread that reads the input can still wait in a read
    // of it, holding the lock of `stdin`, which the exit handlers would wait
    // for: the process ends without them)
    std::cout.flush();
    std::_Exit(0);
}
