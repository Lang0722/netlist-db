#include "query/params/element_items.h"

#include <algorithm>
#include <string_view>

#include "query/rcl.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

Item param_item(const Database& db, const ParamDef& p) {
    Item item;
    item.name = string(db.name(p.name));
    item.sym = p.name;
    item.param = &p;
    return item;
}

// The parameter `p`, which has no value for the reason `why`
Item failed_item(const Database& db, const ParamDef& p, string why) {
    Item item = param_item(db, p);
    item.source = Item::Source::Fail;
    item.text = std::move(why);
    return item;
}

// An item with the built-in name `name` (in lower case) and the value
// `number`, which the chain shows as `shown`
Item builtin_item(const Database& db, string_view name, double number, string shown) {
    Item item;
    item.name = string(name);
    db.names.find(name, item.sym);
    item.source = Item::Source::Builtin;
    item.number = number;
    item.text = std::move(shown);
    return item;
}

Item rcl_item(RclItem read) {
    Item item;
    item.name = std::move(read.name);
    item.sym = read.sym;
    switch (read.source) {
    case RclItem::Source::Param: item.source = Item::Source::Param; break;
    case RclItem::Source::Word: item.source = Item::Source::Word; break;
    case RclItem::Source::Fail: item.source = Item::Source::Fail; break;
    }
    item.param = read.param;
    item.text = std::move(read.text);
    item.loc = read.loc;
    item.caveats = std::move(read.caveats);
    return item;
}

// The Sym of the built-in name `name`, or kNoSym
Sym sym_of(const Database& db, string_view name) {
    Sym sym = kNoSym;
    db.names.find(name, sym);
    return sym;
}

const ParamDef* param_named(View<ParamDef> params, Sym name) {
    if (name == kNoSym) return nullptr;
    for (const ParamDef& p : params) {
        if (p.name == name) return &p;
    }
    return nullptr;
}

// The parameters of an X line. With no binding, the scope of an override
// is not known: only a number has a value.
std::vector<Item> x_items(const Database& db, View<ParamDef> params, LastLine last) {
    const Sym m = sym_of(db, "m");
    std::vector<Item> items;
    for (const ParamDef& p : params) {
        if (p.name == m || p.has_num) {
            items.push_back(param_item(db, p));
        } else if (last == LastLine::Instance) {
            items.push_back(param_item(db, p));
            items.back().in_new_instance = true;
        } else {
            items.push_back(failed_item(
                db, p,
                "the subckt that the line calls has no visible definition on this path, and "
                "HSPICE evaluates an override in the scope of the new instance: not resolved"));
        }
    }
    return items;
}

// Whether the parameter `p` of a V or I line is its transient function
bool is_source_function(const Database& db, const ParamDef& p) {
    static constexpr string_view kFunctions[] = {"pulse", "sin", "exp", "pwl",
                                                 "sffm",  "am",  "pat"};
    const string_view name = db.name(p.name);
    const bool named = std::any_of(std::begin(kFunctions), std::end(kFunctions),
                                   [&](string_view f) { return equals_ignore_case(f, name); });
    return named && !written_with_key(db, p);
}

// The parameters of a V or I line
std::vector<Item> source_items(const Database& db, View<ParamDef> params) {
    const Sym dc = sym_of(db, "dc");
    const Sym ac = sym_of(db, "ac");
    const Sym acphase = sym_of(db, "acphase");
    const ParamDef* dc_value = param_named(params, dc);
    const ParamDef* function = nullptr;
    for (const ParamDef& p : params) {
        if (function == nullptr && is_source_function(db, p)) function = &p;
    }

    std::vector<Item> items;
    if (dc_value != nullptr) {
        items.push_back(param_item(db, *dc_value));
    } else if (function != nullptr) {
        Item item;
        item.name = "dc";
        item.sym = dc;
        item.source = Item::Source::SourceT0;
        item.param = function;
        item.td = param_named(params, sym_of(db, "td"));
        items.push_back(std::move(item));
    } else {
        items.push_back(builtin_item(db, "dc", 0.0, "0 (no DC value on the line)"));
        items.back().caveats.push_back("the line has no DC value and no function: its DC value "
                                       "is 0, as in SPICE (not probed)");
    }

    const bool has_phase = param_named(params, acphase) != nullptr;
    for (const ParamDef& p : params) {
        if (p.name == dc) continue;
        if (is_source_function(db, p)) {
            const string waveform =
                "a " + string(db.name(p.name)) + " waveform has no single value: ";
            items.push_back(failed_item(
                db, p,
                waveform + (dc_value != nullptr
                                ? "`.op` uses the DC value of the line (golden `src_forms`)"
                                : "with no DC value on the line, `dc` is its value at t=0")));
            continue;
        }
        items.push_back(param_item(db, p));
        if (p.name == ac && !has_phase) {
            // golden `src_ac_default_phase`
            items.push_back(
                builtin_item(db, "acphase", 0.0, "0 (no AC phase on the line: the default)"));
        }
    }
    // the parts of a source have fixed names, whatever the deck spells
    // (`DC 1`)
    for (Item& item : items) {
        if (item.sym == kNoSym) continue;
        if (item.sym == dc) item.name = "dc";
        if (item.sym == ac) item.name = "ac";
        if (item.sym == acphase) item.name = "acphase";
    }
    return items;
}

} // namespace

ElementItems element_items(const Database& db, ElemAt at, LastLine last) {
    const Def& holder = db.def(at.holder);
    const Element& e = holder.elements[at.elem];
    const View<ParamDef> params = holder.params_of(e);
    ElementItems read;
    switch (e.kind) {
    case ElemKind::Resistor:
    case ElemKind::Capacitor:
    case ElemKind::Inductor: {
        RclReading reading = read_rcl(db, at.holder, at.elem);
        for (RclItem& item : reading.items) read.items.push_back(rcl_item(std::move(item)));
        read.model = reading.model;
        read.caveats = std::move(reading.caveats);
        break;
    }
    case ElemKind::Vsource:
    case ElemKind::Isource: read.items = source_items(db, params); break;
    case ElemKind::Instance:
        read.items = x_items(db, params, last);
        read.model = e.model;
        break;
    case ElemKind::Other:
        for (const ParamDef& p : params) {
            read.items.push_back(failed_item(
                db, p, "element type not parsed: its parameters are not resolved"));
        }
        break;
    default:
        for (const ParamDef& p : params) read.items.push_back(param_item(db, p));
        read.model = e.model;
        break;
    }
    return read;
}

} // namespace spice::query
