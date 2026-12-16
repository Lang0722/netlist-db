#include "query/netkey.h"

#include "text/chars.h"

namespace spice::query {

bool is_ground_name(std::string_view name) {
    return is_one_of(name, {"0", "gnd", "gnd!", "ground"});
}

std::uint32_t net_key(const Database& db, Sym name) {
    return is_ground_name(db.name(name)) ? kGroundKey : name.index;
}

} // namespace spice::query
