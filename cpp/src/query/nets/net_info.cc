#include "query/nets/net_info.h"

#include "query/nets/found_net.h"
#include "query/show.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

string_view trimmed(string_view text) { return trim_end(trim_start(text)); }

// Reads `asked`, which is no net of `scope_path`, as an instance path
// below the scope, a `.` and a net of that instance, at each `.` from the
// last one. The first reading that names a net sets `answer`, and `local`
// to the net as its instance names it. With no such reading, `error`
// becomes the error of the first reading (the name has a `.` and is no
// net of the scope, so the errors of the full name are the useful ones),
// and stays as it is when there is no reading.
bool below_scope(const Database& db, string_view scope_path, string_view asked, NetView view,
                 const Page& page, NetAnswer& answer, string& local, QueryError& error) {
    const string_view scope = trimmed(scope_path);
    const string above = scope.empty() || scope == "." ? string() : string(scope) + ".";
    bool has_first = false;
    QueryError first;
    for (std::size_t dot = asked.rfind('.'); dot != string_view::npos;
         dot = dot == 0 ? string_view::npos : asked.rfind('.', dot - 1)) {
        const string_view instance = trimmed(asked.substr(0, dot));
        const string_view net = trimmed(asked.substr(dot + 1));
        if (instance.empty() || net.empty()) continue;
        QueryError reading;
        const string path = above + string(instance);
        if (net_at(db, path, net, view, page, answer, reading) == NetLookup::Found) {
            local = answer.chain.local(net);
            return true;
        }
        if (!has_first) first = std::move(reading);
        has_first = true;
    }
    if (has_first) error = std::move(first);
    return false;
}

// Whether the instance `scope_path` has a net `net`, as written (in the
// logical view)
bool has_net(const Database& db, string_view scope_path, string_view net) {
    Chain chain;
    FoundNet found;
    QueryError error;
    const string_view asked = trimmed(net);
    return !asked.empty() && net_chain(db, scope_path, chain, error) &&
           find_net(db, chain.end().def(), chain.local(asked), NetView::Logical, found, error);
}

// A caveat for each other net with the HSPICE full name of the net
// `local` of the instance `info.scope` (`x1.n` is the net `n` of `x1`,
// and also a top-level net written `x1.n`): HSPICE joins them into one
// node, so their pins are on this net too. Ground and the `.global` names
// are one net already.
std::vector<string> full_name_collisions(const Database& db, const NetInfo& info,
                                         string_view local_as_asked) {
    std::vector<string> caveats;
    if (info.is_ground || info.is_global) return caveats;
    const string local = ascii_lower(local_as_asked);
    const string full = info.scope.empty() ? local : info.scope + "." + local;
    auto read_as = [&](string_view instance, string_view net) {
        if (net.empty() || (instance == info.scope && net == local)) return;
        if (!has_net(db, instance, net)) return;
        const string at = instance.empty() ? "at the top level" : "of instance " + ticked(instance);
        caveats.push_back(ticked(full) + " is also the full name of net " + ticked(net) + " " +
                          at +
                          ": HSPICE joins the nets that have one full name into one node "
                          "(golden `node_dotted_collision`, `node_dotted_two_splits_a`), so "
                          "its pins are on this net too. This answer lists the pins of one of "
                          "them: net_info(\"" +
                          string(instance) + "\", \"" + string(net) + "\") lists the others");
    };
    if (full.find('.') == string::npos) return caveats;
    read_as("", full);
    for (std::size_t dot = full.find('.'); dot != string::npos; dot = full.find('.', dot + 1)) {
        read_as(string_view(full).substr(0, dot), string_view(full).substr(dot + 1));
    }
    return caveats;
}

} // namespace

bool net_by_full_name(const Database& db, string_view scope_path, string_view net, NetView view,
                      const Page& page, NetAnswer& answer, std::vector<string>& notes,
                      QueryError& error) {
    const string_view asked = trimmed(net);
    notes.clear();
    string local;
    switch (net_at(db, scope_path, asked, view, page, answer, error)) {
    case NetLookup::Found: local = answer.chain.local(asked); break;
    case NetLookup::Failed: return false;
    case NetLookup::NoSuchNet:
        if (!below_scope(db, scope_path, asked, view, page, answer, local, error)) return false;
        notes.push_back(ticked(asked) + " is read as an HSPICE full node name: net " +
                        ticked(local) + " of instance " + ticked(answer.info.scope));
        break;
    }
    for (string& caveat : full_name_collisions(db, answer.info, local)) {
        notes.push_back(std::move(caveat));
    }
    std::vector<string>& caveats = answer.info.caveats;
    caveats.insert(caveats.begin(), notes.begin(), notes.end());
    return true;
}

bool net_info(const Database& db, string_view scope_path, string_view net, NetView view,
              const Page& page, NetInfo& answer, QueryError& error) {
    NetAnswer found;
    std::vector<string> notes;
    if (!net_by_full_name(db, scope_path, net, view, page, found, notes, error)) return false;
    answer = std::move(found.info);
    return true;
}

} // namespace spice::query
