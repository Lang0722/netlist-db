#include "query/netkey.h"

#include <algorithm>

#include "text/chars.h"

namespace spice::query {

bool is_ground_name(std::string_view name) {
    for (std::string_view ground : kGroundNames) {
        if (equals_ignore_case(name, ground)) return true;
    }
    return false;
}

std::uint32_t net_key(const Database& db, Sym name) {
    return is_ground_name(db.name(name)) ? kGroundKey : name.index;
}

std::uint32_t asked_key(const Database& db, std::string_view name) {
    if (is_ground_name(name)) return kGroundKey;
    Sym sym;
    return db.names.find(name, sym) ? sym.index : kNoKey;
}

bool is_global_key(const Database& db, std::uint32_t key) {
    return key != kGroundKey &&
           std::find(db.globals.begin(), db.globals.end(), Sym{key}) != db.globals.end();
}

GroundSyms::GroundSyms(const Database& db) {
    for (std::string_view name : kGroundNames) {
        if (db.names.find(name, syms_[count_])) ++count_;
    }
}

std::uint32_t GroundSyms::key(Sym node) const {
    const auto end = syms_.begin() + static_cast<std::ptrdiff_t>(count_);
    return std::find(syms_.begin(), end, node) != end ? kGroundKey : node.index;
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

std::string_view DefNets::name_for(std::uint32_t key, Sym node) const {
    return key == net_key(db_, node) ? db_.name(node) : name(key);
}

std::vector<std::size_t> DefNets::ports_on(std::uint32_t key) const {
    std::vector<std::size_t> places;
    const std::vector<Sym>& ports = db_.def(def_).ports;
    for (std::size_t p = 0; p < ports.size(); ++p) {
        if (this->key(ports[p]) == key) places.push_back(p);
    }
    return places;
}

bool DefNets::is_port(std::uint32_t key) const {
    for (const Sym port : db_.def(def_).ports) {
        if (this->key(port) == key) return true;
    }
    return false;
}

const NetIndex& DefNets::index() const {
    return db_.net_index.get(def_, [&] { return NetIndex(db_, db_.def(def_), joins_); });
}

std::string_view DefNets::moved_to(Sym node) const {
    const std::uint32_t own = net_key(db_, node);
    const std::uint32_t key = joined(own);
    return key == own ? std::string_view() : name(key);
}

} // namespace spice::query
