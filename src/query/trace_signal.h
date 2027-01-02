// `trace_signal`: the way of a signal through gates, transistors and blocks (src/signal): back to
// what decides a net, forward to what follows it, or from one net to another.
// docs/QUERIES.md, "Following a signal".
#pragma once

#include <cstdint>
#include <string_view>

#include "query/answers.h"
#include "query/session.h"

namespace spice::query {

struct SignalTraceOptions {
    SignalDir direction = SignalDir::Back;
    // Not empty: the shortest way between the net and this one, whichever way the signal goes.
    // `direction` does not count then.
    std::string_view to;
    // How many steps far; none: 20, and with `to` as far as it takes
    bool has_depth = false;
    std::uint32_t depth = 0;
    // A trace stops at registers, and only goes through the one where it starts. True: through
    // each of them
    bool through_registers = false;
    // The net and `to` are full names from the root, also where the instance that is asked has such
    // a net or an instance of that name itself
    bool are_full_names = false;
};

// `net` and `to` are nets of the instance `scope_path` (empty: the root) or below it, or full names
// from the root. A small cell is one step; the instance asked, and those that the nets are in, are
// not: their transistors are shown.
bool trace_signal(const Session& session, std::string_view scope_path, std::string_view net,
                  const SignalTraceOptions& options, const Page& page, SignalTraceInfo& answer,
                  QueryError& error);

} // namespace spice::query
