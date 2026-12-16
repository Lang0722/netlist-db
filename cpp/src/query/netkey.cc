#include "query/netkey.h"

#include "text/chars.h"

namespace spice::query {

bool is_ground_name(std::string_view name) {
    return is_one_of(name, {"0", "gnd", "gnd!", "ground"});
}

std::uint32_t net_key(const Database& db, Sym name) {
    return is_ground_name(db.name(name)) ? kGroundKey : name.index;
}

DefNets::DefNets(const Database& db, DefId def) : db_(db), def_(def), joins_(nullptr) {
    const ConnectUnion* outcome = connect_outcome(db, def);
    if (outcome != nullptr && outcome->joins()) joins_ = outcome;
}

const ConnectedNet* DefNets::connected(std::uint32_t key) const {
    return joins_ ? joins_->net(key) : nullptr;
}

std::string_view DefNets::name(std::uint32_t key) const {
    return key == kGroundKey ? std::string_view("0") : db_.name(Sym{key});
}

std::string_view DefNets::moved_to(Sym node) const {
    const std::uint32_t own = net_key(db_, node);
    const std::uint32_t key = joined(own);
    return key == own ? std::string_view() : name(key);
}

} // namespace spice::query
