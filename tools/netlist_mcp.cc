// netlist-mcp [NETLIST]
//
// The MCP server on standard input and output, which another program starts:
// an agent asks it about netlists (mcp/server.h). NETLIST: the one that is
// open from the start.
#include <filesystem>
#include <iostream>
#include <string>
#include <system_error>

#ifdef _WIN32
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#endif

#include "mcp/server.h"

int main(int argc, char** argv) {
    const std::string file = argc > 1 ? argv[1] : "";
    if (argc > 2 || file.rfind('-', 0) == 0) {
        (file == "--help" ? std::cout : std::cerr)
            << "usage: netlist-mcp [NETLIST]\n"
               "An MCP server about HSPICE netlists, for an agent that starts it. It reads its\n"
               "messages from the standard input.\n";
        return file == "--help" ? 0 : 2;
    }
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    std::ios::sync_with_stdio(false);
    std::error_code failed;
    spice::mcp::Server server(std::filesystem::current_path(failed).string(), file);
    server.run(std::cin, std::cout);
    return 0;
}
