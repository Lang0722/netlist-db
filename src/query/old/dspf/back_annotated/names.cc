#include "query/old/dspf/back_annotated/names.h"

#include <utility>

#include "dspf/terminal.h"
#include "query/old/netkey.h"
#include "query/old/paths/flat.h"
#include "query/old/show.h"
#include "query/old/text.h"

namespace spice::query::old::dspf {

namespace {

using std::string;
using std::string_view;

// A pin on the net, or a port; `key` before `.connect`
bool def_has_net(const Database& db, DefId def, std::uint32_t key) {
    if (key == kNoKey) return false;
    const DefNets nets(db, def);
    key = nets.joined(key);
    return !nets.pins(key).empty() || nets.is_port(key);
}

// The record of the engine for an element kind of this model
RecordKind record_kind(ElemKind kind) {
    switch (kind) {
    case ElemKind::Resistor: return RecordKind::Resistor;
    case ElemKind::Capacitor: return RecordKind::Capacitor;
    case ElemKind::Inductor: return RecordKind::Inductor;
    case ElemKind::Vsource: return RecordKind::VoltageSource;
    case ElemKind::Isource: return RecordKind::CurrentSource;
    case ElemKind::Mosfet: return RecordKind::Mosfet;
    case ElemKind::Bjt: return RecordKind::Bjt;
    case ElemKind::Diode: return RecordKind::Diode;
    case ElemKind::Instance: return RecordKind::SubcktCall;
    default: return RecordKind::OtherElement;
    }
}

} // namespace

Resolver::Resolver(const Database& db, BindScope scope, Chars chars)
    : db_(db), def_(scope.def), tree_(db, std::move(scope), chars.divider),
      chars_(std::move(chars)) {}

NameFit Resolver::finish() {
    fit_.below.finish(tree_);
    return std::move(fit_);
}

void Resolver::block(std::uint32_t index, string_view name, std::uint32_t key) {
    if (def_has_net(db_, def_, key)) return;
    const string& divider = chars_.divider;
    const std::size_t cut = name.rfind(divider);
    if (cut == string_view::npos || cut == 0 || cut + divider.size() == name.size()) {
        fit_.unmatched.emplace_back(name);
        return;
    }
    fit_.hierarchical = true;
    const string_view above = name.substr(0, cut);
    const string_view local = name.substr(cut + divider.size());
    std::uint32_t at = 0;
    BelowMiss miss;
    if (!tree_.instance(above, at, miss)) {
        fit_.of(Reason::InstanceMissing).add(NameOf::Block, [&] {
            return ticked(name) + " (" + miss_text(above, miss) + ")";
        });
        return;
    }
    const DefId def = tree_.level(at).scope.def;
    const std::uint32_t local_key = asked_key(db_, local);
    if (!def_has_net(db_, def, local_key)) {
        fit_.of(Reason::NetMissing).add(NameOf::Block, [&] {
            return ticked(name) + " (no net " + ticked(local) + " in " + place(at) + ")";
        });
        return;
    }
    fit_.below.add(at, DefNets(db_, def).joined(local_key), index);
}

void Resolver::record(std::uint32_t block, string_view net, string_view instance,
                      string_view pin) {
    ++fit_.pins.records;
    if (instance.find(chars_.divider) != string_view::npos) fit_.hierarchical = true;
    BelowElement found;
    BelowMiss miss;
    if (!tree_.element(instance, found, miss)) {
        const Reason reason =
            miss.end == instance.size() ? Reason::DeviceMissing : Reason::InstanceMissing;
        string_view read;
        const bool has_letter = without_letter(instance, miss, read);
        fit_.of(reason).add(NameOf::Record, [&] {
            string why = miss_text(instance, miss);
            if (has_letter) {
                why += ", and HSPICE does not read the path without its letter as " + ticked(read);
            }
            return ticked(instance) + " of `*|NET " + string(net) + "` (" + why + ")";
        });
        if (fit_.not_expanded.empty() || fit_.not_expanded.back() != block) {
            fit_.not_expanded.push_back(block);
        }
        return;
    }
    const string why = pin_problem(found, pin);
    if (why.empty()) {
        ++fit_.pins.resolved;
        return;
    }
    fit_.of(Reason::PinUnknown).add(NameOf::Record, [&] {
        return "`" + string(instance) + chars_.delimiter + string(pin) + "` (" + why + ")";
    });
}

// `MXB0/XI0/MN1` read as `XB0/XI0/MN1`. HSPICE does not read it so (kit
// `dspf_hier`, `hier_device_letter`): the diagnostic only says what it
// would name.
bool Resolver::without_letter(string_view instance, const BelowMiss& miss, string_view& read) {
    if (miss.start != 0 || !without_device_letter(instance, chars_.divider, read)) return false;
    BelowElement found;
    BelowMiss ignored;
    return tree_.element(read, found, ignored);
}

// Empty when the pin names a terminal
string Resolver::pin_problem(const BelowElement& found, string_view pin) const {
    const BindScope& scope = tree_.level(found.at).scope;
    const Def& def = db_.def(scope.def);
    const Element& e = def.elements[found.elem];
    if (e.kind != ElemKind::Instance) {
        const std::size_t pins = def.pins_of(e).size();
        std::size_t terminal = 0;
        if (terminal_of(record_kind(e.kind), e.letter, pins, pin, terminal)) return "";
        return "a " + string(kind_name(e.kind, e.letter)) + " with " + std::to_string(pins) +
               " pins; default terminal names " + terminal_names(record_kind(e.kind), e.letter);
    }
    const DefId target =
        e.callee != kNoSym ? bind_in(db_, scope.def, scope.context, e.callee) : kNoDef;
    if (target == kNoDef) {
        const string_view callee = e.callee != kNoSym ? db_.name(e.callee) : "";
        return "it calls subckt " + ticked(callee) +
               ", which has no visible definition on this path";
    }
    const std::vector<Sym>& ports = db_.def(target).ports;
    std::size_t number = 0;
    if (read_count(pin, number) && number >= 1 && number <= ports.size()) return "";
    Sym name;
    if (db_.names.find(pin, name)) {
        for (const Sym port : ports) {
            if (port == name) return "";
        }
    }
    return "subckt `" + def_name(db_, target) + "` has no port " + ticked(pin);
}

string Resolver::place(std::uint32_t at) const {
    const Below& level = tree_.level(at);
    const string def = ticked(def_name(db_, level.scope.def));
    return level.path.empty() ? def : def + " at " + ticked(level.path);
}

string Resolver::miss_text(string_view written, const BelowMiss& miss) const {
    const string name = ticked(written.substr(miss.start, miss.end - miss.start));
    const string where = place(miss.at);
    const Def& def = db_.def(tree_.level(miss.at).scope.def);
    switch (miss.why) {
    case BelowMiss::Why::NoElement: break;
    case BelowMiss::Why::NotInstance: {
        const Element& e = def.elements[miss.elem];
        return name + " in " + where + " is a " + string(kind_name(e.kind, e.letter)) +
               ", not an instance";
    }
    case BelowMiss::Why::Unbound: {
        const Sym callee = def.elements[miss.elem].callee;
        return name + " in " + where + " calls subckt " +
               ticked(callee != kNoSym ? db_.name(callee) : "") +
               ", which has no visible definition";
    }
    }
    return "no " + name + " in " + where;
}

} // namespace spice::query::old::dspf
