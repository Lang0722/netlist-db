#include "query/nets/found_net.h"

#include <algorithm>

#include "query/names.h"
#include "query/show.h"
#include "text/chars.h"

namespace spice::query {

using std::string;

bool find_net(const Database& db, DefId def, std::string_view asked, FoundNet& found) {
    const DefNets nets(db, def);
    found = FoundNet{};
    found.asked_key = asked_key(db, asked);
    found.key = nets.joined(found.asked_key);
    found.pins = nets.pins(found.key);
    found.is_ground = found.key == kGroundKey;
    found.is_global = nets.is_global(found.key);
    found.is_port = !nets.ports_on(found.key).empty();
    found.connected = nets.connected(found.key);
    return !found.pins.empty() || found.is_port || found.is_global || found.is_ground ||
           found.connected != nullptr;
}

bool no_such_net(const Database& db, DefId def, std::string_view asked, QueryError& error) {
    std::vector<SuggestedName> names;
    auto add = [&](Sym net) {
        const std::string_view name = db.name(net);
        if (!equals_ignore_case(name, asked)) names.push_back({name, string(name)});
    };
    for (std::uint32_t key : DefNets(db, def).keys()) {
        if (key != kGroundKey) add(Sym{key});
    }
    for (Sym port : db.def(def).ports) add(port);
    return not_found(error, "net in `" + def_name(db, def) + "`", asked,
                     suggest_names(asked, names));
}

string shown_name(const Database& db, const FoundNet& found, DefId def, std::string_view asked) {
    if (found.is_ground && found.asked_key == kGroundKey) return string(asked);
    if (found.key != found.asked_key) return string(DefNets(db, def).name(found.key));
    Sym spelled;
    return string(db.names.find(asked, spelled) ? db.name(spelled) : asked);
}

std::vector<string> unparsed_on(const Database& db, DefId def, View<NetPin> pins) {
    const Def& d = db.def(def);
    std::vector<string> names;
    std::uint32_t last = kNoElem;
    for (const NetPin& pin : pins) {
        // the pins of one element are next to each other
        if (pin.elem == last || d.elements[pin.elem].kind != ElemKind::Other) continue;
        last = pin.elem;
        names.emplace_back(db.name(d.elements[pin.elem].name));
    }
    return names;
}

View<SkippedLine> skipped_in(const Database& db, DefId def) {
    auto before = [](const SkippedLine& line, DefId wanted) { return line.def < wanted; };
    auto after = [](DefId wanted, const SkippedLine& line) { return wanted < line.def; };
    const auto first = std::lower_bound(db.skipped.begin(), db.skipped.end(), def, before);
    const auto last = std::upper_bound(first, db.skipped.end(), def, after);
    return {db.skipped.data() + (first - db.skipped.begin()),
            db.skipped.data() + (last - db.skipped.begin())};
}

} // namespace spice::query
