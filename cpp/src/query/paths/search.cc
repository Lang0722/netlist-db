// The search of `walk`: the instances whose full names are prefixes of
// the path, in the creation order of HSPICE, the element that the path
// names, the caveats of a shared full name, and the errors of a path that
// names no element.
//
// Two instances with one place in the path, one definition and one lookup
// context have the same instances below them, and the later one never
// creates an instance first, so only the first is kept, and it counts for
// both. A definition that is not hot has one context, so on a deck with
// no nested definitions the search has at most one instance for each `.`
// of the path.
#include <algorithm>
#include <unordered_map>

#include "query/names.h"
#include "query/paths/elem_names.h"
#include "query/paths/flat.h"
#include "query/show.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::size_t;
using std::string;
using std::string_view;
using std::uint32_t;
using std::uint64_t;

// "No instance"
constexpr uint32_t kNoInst = UINT32_MAX;

// One instance of a search: its full name is the path up to `pos`,
// without the `.` there.
struct Inst {
    DefId def;
    size_t pos = 0;       // the start of the rest of the path (0 for the root)
    uint32_t context = 0; // its lookup context (WalkContexts): 0 when `def` is not hot
    // The instance above it (kNoInst for the root), and its X line in the
    // definition of that instance
    uint32_t parent = kNoInst;
    uint32_t elem = 0;
};

// An element that the whole path names: the element `elem` of the
// definition of the instance `inst` of the search.
struct Found {
    uint32_t inst = kNoInst;
    uint32_t elem = 0;

    bool is_set() const { return inst != kNoInst; }
    bool operator==(Found other) const { return inst == other.inst && elem == other.elem; }
};

// A kept instance of the search, and an instance whose X line makes an
// instance that it stands for.
struct Made {
    uint32_t kept = 0;
    uint32_t by = 0;
};

// What a kept instance is kept for: a place in the path, a definition and
// a lookup context
struct Place {
    size_t pos = 0;
    DefId def;
    uint32_t context = 0;

    bool operator==(const Place& other) const {
        return pos == other.pos && def == other.def && context == other.context;
    }
};

struct PlaceHash {
    size_t operator()(const Place& place) const {
        uint64_t hash = 0xcbf29ce484222325;
        for (uint64_t part : {uint64_t{place.pos}, uint64_t{place.def.index},
                              uint64_t{place.context}}) {
            hash = (hash ^ part) * 0x100000001b3;
        }
        return static_cast<size_t>(hash);
    }
};

// Which rule picked the element of a path
enum class PickedBy {
    ElementRule,  // the element rule of HSPICE (golden `elem_dotted_name_collision`)
    InstanceRule, // the instance rule (golden `hier_dotted_collision_order`)
    // Neither: a device with a `.` in its name, whose instance does not
    // have the full name before the last `.` of the path (not probed)
    DottedName,
};

// The element that a search takes, and why
struct Pick {
    Found found;
    PickedBy by = PickedBy::ElementRule;
};

// The first item of `items` that `wanted` accepts, or one that is not set
template <class Wanted>
Found first_where(const std::vector<Found>& items, Wanted wanted) {
    for (Found f : items) {
        if (wanted(f)) return f;
    }
    return {};
}

// The search of one path through the instances whose full names are
// prefixes of it
class Search {
  public:
    // A search of `full` (the path, trimmed, as asked) from the root `root`
    Search(const Database& db, string_view full, DefId root);

    // Visits the instances in creation order. False, with `error`, when
    // the path has more readings than the budget allows.
    bool expand(QueryError& error);
    // Sets `pick` to the element that the path names for `want`. False,
    // with `error`, when it names none.
    bool pick(Want want, Pick& pick, QueryError& error) const;
    // The walk that ends at the element of `pick`
    Walk walked(const Pick& pick) const;

  private:
    const Def& def_of(const Inst& it) const { return db_.def(it.def); }
    const Element& element(Found f) const { return def_of(insts_[f.inst]).elements[f.elem]; }
    DefId bind(const Inst& it, Sym callee) const;
    bool keep(const Place& place, uint32_t parent, uint32_t elem, uint32_t& kept,
              QueryError& error);
    std::vector<uint64_t> multiplicities() const;
    size_t element_place() const;
    bool dotted_device(Found& found, QueryError& error) const;
    std::vector<uint32_t> chain(uint32_t at) const;
    std::vector<string> caveats(const std::vector<uint32_t>& chain, const Pick& pick) const;
    string shown(const Inst& it, uint32_t elem) const;
    bool hidden(Found f, QueryError& error) const;
    bool no_element(QueryError& error) const;

    const Database& db_;
    string_view full_;
    string lower_; // `full_` in lower case
    WalkContexts contexts_;
    std::vector<Inst> insts_; // in creation order
    // By place in the path: the first instance there
    std::vector<uint32_t> first_;
    std::unordered_map<Place, uint32_t, PlaceHash> kept_;
    // The instances that are not kept count through these (sorted by the
    // place of the kept instance once the search is done)
    std::vector<Made> made_;
    // The elements that the whole path names, in creation order: X lines
    // and devices
    std::vector<Found> found_x_;
    std::vector<Found> found_dev_;
    // The most instances and lookup scopes of the search
    size_t budget_ = 0;
};

Search::Search(const Database& db, string_view full, DefId root)
    : db_(db), full_(full), lower_(ascii_lower(full)), first_(full.size() + 2, kNoInst) {
    Inst top;
    top.def = root;
    top.context = contexts_.id(root_context(db, root));
    insts_.push_back(top);
    first_[0] = 0;
    // as the hierarchy analysis: only a deck that also stops it can get
    // over this
    size_t lines = 0;
    for (const Def& d : db.defs) lines += d.elements.size();
    budget_ = 4 * (db.defs.size() + lines) + kBaseBudget;
}

// The definition that an X line calling `callee` in the instance `it`
// binds to, or kNoDef
DefId Search::bind(const Inst& it, Sym callee) const {
    if (callee == kNoSym) return kNoDef;
    return bind_in(db_, it.def, contexts_.get(it.context), callee);
}

// At each instance, the elements whose names continue the path either end
// it (they are found) or are X lines that make the next instances.
bool Search::expand(QueryError& error) {
    for (uint32_t k = 0; k < insts_.size(); ++k) {
        const Inst it = insts_[k];
        const Def& d = def_of(it);
        // the context of the instances that it makes, found once
        bool has_below = false;
        uint32_t below = 0;
        for (const PathCandidate& c : path_candidates(db_, it.def, full_.substr(it.pos))) {
            const Element& e = d.elements[c.elem];
            const bool is_x = e.kind == ElemKind::Instance;
            const size_t end = it.pos + c.length;
            if (end == full_.size()) {
                (is_x ? found_x_ : found_dev_).push_back({k, c.elem});
                continue;
            }
            if (!is_x) continue;
            const DefId target = bind(it, e.callee);
            if (target == kNoDef) continue;
            uint32_t context = 0;
            if (db_.hier.defs[target.index].hot) {
                if (!has_below) {
                    std::vector<DefId> scopes;
                    const std::vector<DefId>& above = contexts_.get(it.context);
                    const bool scoped = context_below(db_, it.def, above, scopes);
                    below = scoped ? contexts_.id(std::move(scopes)) : it.context;
                    has_below = true;
                }
                context = below;
            }
            uint32_t kept = 0;
            if (!keep({end + 1, target, context}, k, c.elem, kept, error)) return false;
            made_.push_back({kept, k});
        }
    }
    // for the multiplicities: a maker is at a lower place than the
    // instance that it makes
    std::sort(made_.begin(), made_.end(), [&](const Made& a, const Made& b) {
        return insts_[a.kept].pos < insts_[b.kept].pos;
    });
    return true;
}

// Sets `kept` to the instance kept for `place`, made by the X line `elem`
// of the instance `parent`: a new one when none is kept there yet.
bool Search::keep(const Place& place, uint32_t parent, uint32_t elem, uint32_t& kept,
                  QueryError& error) {
    auto found = kept_.find(place);
    if (found != kept_.end()) {
        kept = found->second;
        return true;
    }
    if (insts_.size() + contexts_.cells() >= budget_) {
        return bad_argument(error,
                            "the path `" + string(full_) + "` has too many readings: more than " +
                                std::to_string(budget_) +
                                " instances and lookup scopes have full names that are "
                                "prefixes of it (instance names with a `.`, nested "
                                "definitions used in very many combinations)");
    }
    kept = static_cast<uint32_t>(insts_.size());
    if (first_[place.pos] == kNoInst) first_[place.pos] = kept;
    Inst made;
    made.def = place.def;
    made.pos = place.pos;
    made.context = place.context;
    made.parent = parent;
    made.elem = elem;
    insts_.push_back(made);
    kept_.emplace(place, kept);
    return true;
}

// `a + b`, or the largest number when the sum is larger
uint64_t saturating_add(uint64_t a, uint64_t b) { return a > UINT64_MAX - b ? UINT64_MAX : a + b; }

// By place in the path: the number of instances with that full name. The
// X lines that the whole path names make the instances at the place
// `full.size() + 1`.
std::vector<uint64_t> Search::multiplicities() const {
    // the number of instances that each kept one stands for: the sum over
    // the instances that make it (`made_` is sorted by place, and a maker
    // is at a lower place, so its number is known first)
    std::vector<uint64_t> stands_for(insts_.size(), 0);
    stands_for[0] = 1;
    for (const Made& m : made_) {
        stands_for[m.kept] = saturating_add(stands_for[m.kept], stands_for[m.by]);
    }
    const size_t end = full_.size() + 1;
    std::vector<uint64_t> count(end + 1, 0);
    for (size_t j = 0; j < insts_.size(); ++j) {
        count[insts_[j].pos] = saturating_add(count[insts_[j].pos], stands_for[j]);
    }
    for (Found f : found_x_) count[end] = saturating_add(count[end], stands_for[f.inst]);
    return count;
}

// The place of the element part of the path: after its last `.` (0 when
// it has none)
size_t Search::element_place() const {
    const size_t dot = full_.rfind('.');
    return dot == string_view::npos ? 0 : dot + 1;
}

// The element rule of HSPICE takes the first instance with the full name
// before the last `.` (the root when the path has none), then the device
// of that name in it.
bool Search::pick(Want want, Pick& pick, QueryError& error) const {
    const uint32_t owner = first_[element_place()];
    const Found device = first_where(found_dev_, [&](Found f) { return f.inst == owner; });
    const Found x = found_x_.empty() ? Found{} : found_x_.front();
    const Found first = want == Want::Element ? device : x;
    const Found second = want == Want::Element ? x : device;
    pick.found = first.is_set() ? first : second;
    if (pick.found.is_set()) {
        pick.by = pick.found == device ? PickedBy::ElementRule : PickedBy::InstanceRule;
        return true;
    }
    pick.by = PickedBy::DottedName;
    return dotted_device(pick.found, error);
}

// The path names no device of the element rule and no X line: a device
// with a `.` in its name in the first instance with its full name, else
// the error.
bool Search::dotted_device(Found& found, QueryError& error) const {
    const size_t place = element_place();
    // a device that only a later instance with that full name holds
    const Found later =
        first_where(found_dev_, [&](Found f) { return insts_[f.inst].pos == place; });
    const Found own =
        first_where(found_dev_, [&](Found f) { return first_[insts_[f.inst].pos] == f.inst; });
    if (later.is_set()) return hidden(later, error);
    if (own.is_set()) {
        found = own;
        return true;
    }
    return found_dev_.empty() ? no_element(error) : hidden(found_dev_.front(), error);
}

// The instances of the search from the root to the instance `at`
std::vector<uint32_t> Search::chain(uint32_t at) const {
    std::vector<uint32_t> chain;
    for (uint32_t k = at; k != kNoInst; k = insts_[k].parent) chain.push_back(k);
    std::reverse(chain.begin(), chain.end());
    return chain;
}

// The caveats of the path whose instances are `chain`: a full name on the
// path that more than one instance gets, and a path that names more than
// one element.
std::vector<string> Search::caveats(const std::vector<uint32_t>& chain, const Pick& pick) const {
    std::vector<string> caveats;
    const std::vector<uint64_t> count = multiplicities();
    std::vector<size_t> places;
    for (size_t k = 1; k < chain.size(); ++k) places.push_back(insts_[chain[k]].pos);
    if (element(pick.found).kind == ElemKind::Instance) places.push_back(full_.size() + 1);
    std::vector<size_t> shared;
    for (size_t place : places) {
        if (count[place] > 1) shared.push_back(place);
    }
    if (!shared.empty()) {
        const size_t place = shared.front();
        const size_t others = shared.size() - 1;
        string more;
        if (others == 1) more = ", and 1 more full name on the path is shared";
        if (others > 1) {
            more = ", and " + std::to_string(others) + " more full names on the path are shared";
        }
        caveats.push_back(std::to_string(count[place]) + " instances have the full name `" +
                          lower_.substr(0, place - 1) + "` (instance names with a `.`)" + more +
                          ": HSPICE gives a full name to the instance it creates first, "
                          "breadth-first, and lists the others as circuit `.` (golden "
                          "`hier_dotted_collision_order`); this answer follows it");
    }

    const size_t named = found_x_.size() + found_dev_.size();
    const size_t place = element_place();
    if (pick.by == PickedBy::DottedName) {
        const string before = ticked(lower_.substr(0, place - 1));
        const string why = first_[place] == kNoInst
                               ? "no instance has the full name " + before
                               : "the first instance with the full name " + before + " has no " +
                                     ticked(lower_.substr(place));
        caveats.push_back("HSPICE splits an element path at its last `.` (golden "
                          "`elem_dotted_name_collision`), and " +
                          why +
                          ": this answer is a device with a `.` in its name. Not probed: HSPICE "
                          "may not find it");
    } else if (named > 1) {
        const char* rule =
            pick.by == PickedBy::ElementRule
                ? "HSPICE splits an element path at its last `.` and takes the element of the "
                  "first instance with the full name before it (golden "
                  "`elem_dotted_name_collision`)"
                : "an instance path names the instance created first (golden "
                  "`hier_dotted_collision_order`)";
        caveats.push_back("`" + lower_ + "` names " + std::to_string(named) +
                          " elements (names with a `.`): " + rule + "; this answer follows it");
    }
    return caveats;
}

Walk Search::walked(const Pick& pick) const {
    const std::vector<uint32_t> on_path = chain(pick.found.inst);
    Walk walk;
    for (uint32_t k : on_path) {
        const Inst& x = insts_[k];
        PathLevel level;
        level.scope = BindScope{x.def, contexts_.get(x.context)};
        if (x.parent != kNoInst) level.x = ElemAt{insts_[x.parent].def, x.elem};
        level.name_length = x.pos == 0 ? 0 : x.pos - 1;
        walk.levels.push_back(std::move(level));
    }
    const Inst& it = insts_[pick.found.inst];
    const Element& e = element(pick.found);
    const DefId binding = e.kind == ElemKind::Instance ? bind(it, e.callee) : kNoDef;
    if (binding == kNoDef) {
        walk.end = Walk::End::Element;
        walk.end_elem = pick.found.elem;
    } else {
        walk.end = Walk::End::Instance;
        walk.end_instance.scope = child_scope(db_, walk.levels.back().scope, binding);
        walk.end_instance.x = ElemAt{it.def, pick.found.elem};
        walk.end_instance.name_length = full_.size();
    }
    walk.path = lower_;
    walk.caveats = caveats(on_path, pick);
    return walk;
}

// The path of the element `elem` of the instance `it`, in lower case
string Search::shown(const Inst& it, uint32_t elem) const {
    return lower_.substr(0, it.pos) + ascii_lower(db_.name(def_of(it).elements[elem].name));
}

// The error of a path whose device `f` only a later instance with its
// full name holds: HSPICE gives the name to the first instance, which has
// no such element (golden `hier_dotted_collision_hidden`).
bool Search::hidden(Found f, QueryError& error) const {
    const Inst& it = insts_[f.inst];
    const Inst& owner = insts_[first_[it.pos]];
    return bad_argument(error, "`" + shown(it, f.elem) +
                                   "` is in a later instance with the full name `" +
                                   lower_.substr(0, it.pos - 1) + "` (a `" + def_name(db_, it.def) +
                                   "`): HSPICE gives that name to the instance it creates first "
                                   "(a `" +
                                   def_name(db_, owner.def) +
                                   "`), which has no such element (golden "
                                   "`hier_dotted_collision_hidden`)");
}

// The error of a path that names no element: the error of the first
// instance with the longest full name.
bool Search::no_element(QueryError& error) const {
    size_t pos = full_.size();
    while (first_[pos] == kNoInst) --pos; // the root is at the place 0
    const Inst& it = insts_[first_[pos]];
    const Def& d = def_of(it);
    // the candidates do not end the path: X lines with no visible
    // definition, or devices
    uint32_t unbound = kNoElem;
    uint32_t device = kNoElem;
    for (const PathCandidate& c : path_candidates(db_, it.def, full_.substr(pos))) {
        const Element& e = d.elements[c.elem];
        if (e.kind != ElemKind::Instance) {
            if (device == kNoElem) device = c.elem;
        } else if (unbound == kNoElem && bind(it, e.callee) == kNoDef) {
            unbound = c.elem;
        }
    }
    if (unbound != kNoElem) {
        const Sym callee = d.elements[unbound].callee;
        return bad_argument(error, "`" + shown(it, unbound) + "` calls subckt `" +
                                       string(callee == kNoSym ? "" : db_.name(callee)) +
                                       "`, which has no visible definition on this path "
                                       "(diagnostic `unresolved_subckt`): the path cannot go on "
                                       "below it");
    }
    if (device != kNoElem) {
        const Element& e = d.elements[device];
        return bad_argument(error, "`" + shown(it, device) + "` is a " +
                                       string(kind_name(e.kind, e.letter)) +
                                       ", not a subckt instance: the path cannot go on below it");
    }
    const string_view rest = full_.substr(pos);
    const string_view segment = rest.substr(0, rest.find('.'));
    const string above = lower_.substr(0, pos);
    std::vector<SuggestedName> names;
    for (const Element& e : d.elements) {
        if (e.alter != 0) continue;
        const string_view name = db_.name(e.name);
        names.push_back({name, above + ascii_lower(name)});
    }
    return not_found(error, "element", full_, suggest_names(segment, names));
}

} // namespace

bool walk_literal(const Database& db, string_view path, Want want, Walk& walked,
                  QueryError& error) {
    DefId root = kRoot;
    switch (db.root.kind) {
    case Root::Kind::TopLevel: break;
    case Root::Kind::Subckt: root = db.root.subckt; break;
    case Root::Kind::None:
        return bad_argument(error, "the deck has no top-level instances (a bare netlist), so "
                                   "instance paths have no root: load it with `top` set to a "
                                   "subckt name");
    }
    const string_view full = trim_end(trim_start(path));
    if (full.empty() || full == ".") {
        walked = Walk{};
        walked.levels.push_back(PathLevel{BindScope{root, root_context(db, root)}, {}, 0});
        return true;
    }
    if (full.back() == '.') {
        return bad_argument(error, "the path `" + string(full) +
                                       "` ends with `.`: name an element after it");
    }
    Search search(db, full, root);
    Pick pick;
    if (!search.expand(error) || !search.pick(want, pick, error)) return false;
    walked = search.walked(pick);
    return true;
}

} // namespace spice::query
