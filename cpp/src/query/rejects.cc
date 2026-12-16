#include "query/rejects.h"

#include <algorithm>
#include <map>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

#include "query/connect.h"
#include "query/expr/builtins.h"
#include "query/expr/parse.h"
#include "query/rcl.h"
#include "query/show.h"
#include "query/text.h"
#include "text/chars.h"
#include "text/number_text.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

// The number that `text` is: a sign, then one number
bool signed_number(string_view text, double& value) {
    text = trim_end(trim_start(text));
    double sign = 1;
    if (!text.empty() && (text[0] == '-' || text[0] == '+')) {
        if (text[0] == '-') sign = -1;
        text.remove_prefix(1);
    }
    if (!whole_number(text, value)) return false;
    value *= sign;
    return true;
}

// Whether `text` has `word` (lower case) in it, in any letter case
bool has_word(string_view text, string_view word) {
    auto same = [](char a, char b) { return ascii_lower(a) == b; };
    return std::search(text.begin(), text.end(), word.begin(), word.end(), same) != text.end();
}

// Whether `text` has the name of a statistical function in it
bool names_statistical(string_view text) {
    for (const char* function : {"agauss", "gauss", "aunif", "unif", "limit"}) {
        if (has_word(text, function)) return true;
    }
    return false;
}

// Names that an expression can use with no `.param`. Only `temper` was
// probed. `hertz` and `time` are HSPICE names for values that depend on
// the frequency and on the time: the checks do not report them.
bool is_known_name(string_view name) { return is_one_of(name, {"temper", "hertz", "time"}); }

// A set of names
class Names {
  public:
    void add(Sym name) { syms_.insert(name.index); }
    bool has(Sym name) const { return syms_.count(name.index) != 0; }

  private:
    std::unordered_set<std::uint32_t> syms_;
};

// The checks of the element lines and of the `.param` statements of one
// deck; `errors` collects their diagnostics.
class FormCheck {
  public:
    FormCheck(const Database& db, bool names) : db_(db), names_(names) {
        for (const Def& d : db.defs) {
            for (const ParamDef& p : d.defaults) anywhere_.add(p.name);
            for (const ParamDef& p : d.params) anywhere_.add(p.name);
            for (const FuncDef& f : d.funcs) {
                funcs_.add(f.name);
                anywhere_.add(f.name);
            }
            for (const ModelDef& m : d.models) {
                models_.add(m.name);
                anywhere_.add(m.name);
                const bool level_3 = m.level_key == ModelDef::LevelKey::Number && m.level == 3;
                if (equals_ignore_case(db.name(m.kind), "l") && !level_3) odd_l_.add(m.name);
            }
            // An override of an X line defines its name in the new
            // instance, also a name that the subckt does not declare
            // (golden `pe_scope_local`).
            for (const Element& e : d.elements) {
                if (e.kind != ElemKind::Instance) continue;
                for (const ParamDef& p : d.params_of(e)) anywhere_.add(p.name);
            }
        }
        for (const Swept& swept : db.swept) anywhere_.add(swept.name);
        for (const ParamDef& p : db.def(kRoot).params) top_params_.add(p.name);
    }

    // Whether the checks of undefined names are on
    bool names() const { return names_; }

    void top_params();
    void top_override_self(const Element& e);
    void element(DefId id, std::size_t index);

    std::vector<Diag> errors;

  private:
    Sym expression_checks(DefId id, std::size_t index);
    void value_then_model(DefId id, std::size_t index, Sym value_word);
    void inductor_level(DefId id, std::size_t index, Sym value_word);
    bool undefined_name(string_view text, const Names& defined, string& name) const;
    const Expr* first_undefined(const Expr& expr, const Names& defined) const;
    bool in_deck(string_view name, const Names& names) const {
        Sym sym;
        return db_.names.find(name, sym) && names.has(sym);
    }
    // "`r1` in subckt `a`"
    string line_place(DefId id, const Element& e) const {
        return ticked(db_.name(e.name)) + " " + def_place(db_, id);
    }

    const Database& db_;
    const bool names_;
    // The names that the deck defines, in any definition and any run:
    // by a `.param`, a default of a `.subckt` line, an override of an X
    // line, a `.param` function, a `.model` card or a sweep (also of a
    // `.data` block)
    Names anywhere_;
    Names models_; // by a `.model` card
    Names funcs_;  // by a `.param` function
    // The `l` cards with no `level=3` (a card of that name can be fine in
    // another scope: the reading of the line decides)
    Names odd_l_;
    Names top_params_; // by a top-level `.param`
    // The card of an L line by its definition, model word and value word
    // (the card does not depend on the other words of the line)
    std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>, const ModelDef*> cards_;
};

// The first name that `expr` uses and that `defined` does not hold, or
// null. The arguments of a call that is neither a built-in function nor a
// `.param` function are not names: `v(out)` and `i(v1)` name a node and
// an element (an output variable).
const Expr* FormCheck::first_undefined(const Expr& expr, const Names& defined) const {
    switch (expr.kind) {
    case Expr::Kind::Num: return nullptr;
    case Expr::Kind::Ident:
        return is_known_name(expr.name) || in_deck(expr.name, defined) ? nullptr : &expr;
    case Expr::Kind::Call:
        if (!is_builtin(expr.name) && !in_deck(expr.name, funcs_)) return nullptr;
        break;
    default: break;
    }
    for (const Expr& part : expr.parts) {
        if (const Expr* found = first_undefined(part, defined)) return found;
    }
    return nullptr;
}

// Sets `name` to the first name that `text` uses and that `defined` does
// not hold, when `text` is an expression that uses one
bool FormCheck::undefined_name(string_view text, const Names& defined, string& name) const {
    Expr expr;
    ExprError error;
    if (!parse_expr(text, expr, error)) return false;
    const Expr* found = first_undefined(expr, defined);
    if (found != nullptr) name = found->name;
    return found != nullptr;
}

// The top-level `.param` statements of the first run whose text names a
// parameter that no top-level statement defines. HSPICE evaluates each
// top-level `.param` at the top level, used or not, and rejects the deck
// (golden `pe_scope_global`, `param_undef_unused`). A definition of an
// `.alter` block counts, so that the check never reports a name that some
// run defines. A function body is not checked: HSPICE runs a deck with an
// unused function whose body names an undefined parameter (golden
// `func_body_unused`).
void FormCheck::top_params() {
    const Def& root = db_.def(kRoot);
    Names top = top_params_;
    for (const FuncDef& f : root.funcs) top.add(f.name);
    for (const Swept& swept : db_.swept) top.add(swept.name);
    // The last definition of each name in the first run wins (golden
    // `dup_param`): only its text is checked.
    std::unordered_map<std::uint32_t, std::size_t> last;
    for (std::size_t i = 0; i < root.params.size(); ++i) {
        if (root.params[i].alter == 0) last[root.params[i].name.index] = i;
    }
    for (std::size_t i = 0; i < root.params.size(); ++i) {
        const ParamDef& p = root.params[i];
        if (p.alter != 0 || p.has_num || !p.has_text || last[p.name.index] != i) continue;
        string name;
        if (!undefined_name(span_text(db_, p.text), top, name)) continue;
        errors.push_back(diag(
            Level::Error, "undefined_param",
            "top-level `.param " + string(db_.name(p.name)) + "` uses " + ticked(name) +
                ", which no top-level `.param` defines: HSPICE evaluates a top-level `.param` at "
                "the top level, used or not, and rejects the deck (\"Undefined parameter or "
                "function definition\", golden `pe_scope_global`, `param_undef_unused`)",
            p.loc));
    }
}

// The top-level X line `e` with an override whose text names the
// overridden parameter, when no top-level `.param` defines it: HSPICE
// looks the name up above the new instance, where nothing defines it
// (golden `ovr_self_global`). The resolution of parameters gives the same
// reason.
void FormCheck::top_override_self(const Element& e) {
    for (const ParamDef& p : db_.def(kRoot).params_of(e)) {
        if (p.has_num || !p.has_text || top_params_.has(p.name)) continue;
        const string_view name = db_.name(p.name);
        const string text = span_text(db_, p.text);
        Expr expr;
        ExprError error;
        if (!has_word(text, ascii_lower(name)) || !parse_expr(text, expr, error)) continue;
        const std::vector<string> used = free_names(expr);
        const bool uses_itself = std::any_of(used.begin(), used.end(), [&](const string& n) {
            return equals_ignore_case(n, name);
        });
        if (!uses_itself) continue;
        const string ticked_name = ticked(name);
        errors.push_back(diag(
            Level::Error, "override_self",
            ticked(db_.name(e.name)) + " at the top level overrides " + ticked_name + " with " +
                ticked(text) + ", which uses " + ticked_name +
                " itself, and no top-level `.param` defines " + ticked_name +
                ": HSPICE rejects the deck (\"cannot redefine parameter to itself\", golden "
                "`ovr_self_global`)",
            e.loc));
    }
}

// The checks of the element line `index` of the definition `id` (not an
// X line)
void FormCheck::element(DefId id, std::size_t index) {
    const Element& e = db_.def(id).elements[index];
    const Sym value_word = expression_checks(id, index);
    if (e.model == kNoSym) return;
    if (e.kind == ElemKind::Resistor) value_then_model(id, index, value_word);
    if (e.kind == ElemKind::Inductor) inductor_level(id, index, value_word);
}

// The checks of the expressions of the parameters of the line: a
// statistical function called directly, and (on a simple R, C or L line)
// an undefined name. Returns the value of R or L, as written, when it is
// one word that names a `.model` card (`R1 1 0 rval rmod`, `L1 1 2 lval
// lmod`), else kNoSym.
Sym FormCheck::expression_checks(DefId id, std::size_t index) {
    const Def& d = db_.def(id);
    const Element& e = d.elements[index];
    const bool rcl = e.kind == ElemKind::Resistor || e.kind == ElemKind::Capacitor ||
                     e.kind == ElemKind::Inductor;
    // An R, C or L line with only nodes, a value and TC numbers: its
    // parameters are expressions (a line with a model word or `key=` is
    // read again by the resolution of parameters).
    std::uint32_t nodes_end = 0;
    const bool simple = rcl && e.model == kNoSym && !d.rcl_end(index, nodes_end);
    // The name of the value of R or L
    const string_view key =
        e.kind == ElemKind::Resistor ? "r" : e.kind == ElemKind::Inductor ? "l" : "";
    Sym value_word = kNoSym;
    for (const ParamDef& p : d.params_of(e)) {
        if (p.has_num || !p.has_text) continue;
        const string text = span_text(db_, p.text);
        if (!key.empty() && equals_ignore_case(db_.name(p.name), key)) {
            Sym word;
            const bool card = db_.names.find(trim_end(trim_start(text)), word) && models_.has(word);
            value_word = card ? word : kNoSym;
        }
        Expr expr;
        ExprError error;
        // A `.param` function hides a built-in function of its name
        // (golden `func_shadow_top`, `stat_user_func`).
        const Expr* statistical = nullptr;
        if (names_statistical(text) && parse_expr(text, expr, error)) {
            statistical = statistical_call(expr, [&](string_view n) { return in_deck(n, funcs_); });
        }
        string name;
        if (statistical != nullptr) {
            errors.push_back(diag(
                Level::Error, "statistical_in_element",
                line_place(id, e) + " calls `" + statistical->name + "()` in " +
                    ticked(ascii_lower(db_.name(p.name))) + " = " + ticked(text) +
                    ": HSPICE rejects a statistical function directly in an element expression "
                    "(\"cannot be defined in expressions directly\", golden `stat_direct`, "
                    "`stat_in_mos`); it belongs in a `.param`",
                e.loc));
        } else if (simple && names_ && undefined_name(text, anywhere_, name)) {
            errors.push_back(diag(
                Level::Error, "undefined_param",
                line_place(id, e) + " uses " + ticked(name) +
                    ", which no `.param`, subckt default, `X`-line override or `.model` card of "
                    "the deck defines: HSPICE rejects the deck (\"Undefined parameter or function "
                    "definition\", golden `unquoted_space`)",
                e.loc));
        }
    }
    return value_word;
}

// An R line with a model word whose value `value_word` names a model card
// too (golden `res_name_model`). The reading of the line looks the cards
// up: only for a line that can fail.
void FormCheck::value_then_model(DefId id, std::size_t index, Sym value_word) {
    if (value_word == kNoSym) return;
    const string why = read_rcl(db_, id, index).rejected;
    if (why.empty()) return;
    const Element& e = db_.def(id).elements[index];
    errors.push_back(diag(Level::Error, "name_then_model", line_place(id, e) + ": " + why, e.loc));
}

// `L1 1 2 1n lmod` with `.model lmod l` and no `level=3` (a `level` that
// is an expression is not checked). HSPICE reads a name, then a model
// name, on an L line as a value and a model (golden `ind_name_model`), so
// the line has no other reason to fail.
void FormCheck::inductor_level(DefId id, std::size_t index, Sym value_word) {
    const Element& e = db_.def(id).elements[index];
    const bool odd = odd_l_.has(e.model) || (value_word != kNoSym && odd_l_.has(value_word));
    if (!odd) return;
    auto [card, is_new] = cards_.try_emplace({id.index, e.model.index, value_word.index}, nullptr);
    if (is_new) {
        const Sym model = read_rcl(db_, id, index).model;
        if (model != kNoSym) card->second = visible_model(db_, id, model);
    }
    const ModelDef* md = card->second;
    if (md == nullptr || !equals_ignore_case(db_.name(md->kind), "l")) return;
    const bool level_not_3 = md->level_key == ModelDef::LevelKey::None ||
                             (md->level_key == ModelDef::LevelKey::Number && md->level != 3);
    if (!level_not_3) return;
    errors.push_back(diag(
        Level::Error, "inductor_model_level",
        line_place(id, e) + " uses the model " + ticked(db_.name(md->name)) +
            ", an `l` card whose `level` is not 3 (the last `level` key counts): HSPICE rejects "
            "the deck (\"is not for L_element, its level must be 3\", golden "
            "`ind_model_nolevel`, `ind_level_twice`)",
        e.loc));
}

// "`.connect a b`"
string statement_text(const Database& db, const ConnectDef& c) {
    return "`.connect " + string(db.name(c.node1)) + " " + string(db.name(c.node2)) + "`";
}

// The Warnings of the statements of the first run of the definition `id`
// that name a node that the definition does not use: HSPICE ignores them
// (connect.h). A statement with a name with a `.` has its own Warning
// (`connect_hier_name`) and gets no other.
void unused_connect_nodes(const Database& db, DefId id, std::vector<Diag>& warnings) {
    const ConnectUnion* outcome = connect_outcome(db, id);
    if (outcome == nullptr) return;
    for (const ConnectUnion::Unused& unused : outcome->unused) {
        const ConnectDef& c = db.def(id).connects[unused.statement];
        Sym dotted;
        if (connect_problem(db, id, c, dotted) == ConnectProblem::Hierarchical) continue;
        const string node(db.name(unused.node));
        warnings.push_back(diag(
            Level::Warning, "connect_unused",
            statement_text(db, c) + " " + def_place(db, id) + " names " + ticked(node) +
                ", which no element line and no port of this level uses: HSPICE ignores the "
                "statement (\"Node " + node + " defined in .connect is invalid, the .connect "
                "ignored\", decks `connect_unused_node`, `connect2_unused_first`, "
                "`connect_global` of `scripts/hspice_kit/connect`). Answers join nothing",
            c.loc));
    }
}

// The statement `c` of the definition `id` joins two of its ports: HSPICE
// rejects the deck. Answers still join the two ports.
Diag two_ports(const Database& db, DefId id, const ConnectDef& c) {
    return diag(Level::Error, "connect_ports",
                statement_text(db, c) + " joins two ports of subckt " + ticked(def_name(db, id)) +
                    ", which makes the definition repeat a port: HSPICE rejects the deck "
                    "(\"subcircuit definition has duplicate node\", deck `connect_two_ports` of "
                    "`scripts/hspice_kit/connect`). Answers still join the two ports into one net",
                c.loc);
}

// The statement `c` of the definition `id` makes ground part of a net
// that keeps the node with the key `kept`: HSPICE replaces ground, finds
// no element on it, and rejects the deck. Answers read the net as ground.
Diag ground_lost(const Database& db, DefId id, const ConnectDef& c, std::uint32_t kept) {
    return diag(Level::Error, "connect_ground",
                statement_text(db, c) + " " + def_place(db, id) +
                    " joins ground to a net that keeps the name " + ticked(db.name(Sym{kept})) +
                    ": HSPICE replaces ground by that node (\"Node 0 is replaced by node n\") and "
                    "rejects the deck (\"No connections on ground node\", decks "
                    "`connect_ground_second`, `connect3_ground_joins_group` of "
                    "`scripts/hspice_kit/connect`). Ground is kept only as the first node of the "
                    "first statement of its net. Answers read the net as ground",
                c.loc);
}

} // namespace

bool m_not_positive(const Database& db, const Element& e, View<ParamDef> params, Sym m,
                    string& text) {
    if (e.kind == ElemKind::Vsource || e.kind == ElemKind::Isource || e.kind == ElemKind::Other) {
        return false;
    }
    for (const ParamDef& p : params) {
        if (p.name != m) continue;
        string written = p.has_text ? span_text(db, p.text) : string();
        double value = p.num;
        if (!p.has_num && !(p.has_text && signed_number(written, value))) return false;
        if (!(value <= 0)) return false;
        text = p.has_text ? std::move(written) : plain_text(value);
        return true;
    }
    return false;
}

FormCounts check_forms(const Database& db, const std::vector<bool>& active, bool names,
                       const std::function<bool(DefId)>& on_path, std::vector<Diag>& diags) {
    FormCheck check(db, names);
    FormCounts counts;
    std::vector<Diag> warnings;
    if (names) check.top_params();
    for (std::uint32_t i = 0; i < db.defs.size(); ++i) {
        const DefId id{i};
        const Def& d = db.defs[i];
        if (!active[i]) continue;
        unused_connect_nodes(db, id, warnings);
        if (!on_path(id)) continue;
        for (std::size_t j = 0; j < d.elements.size(); ++j) {
            const Element& e = d.elements[j];
            if (e.alter != 0 || e.kind == ElemKind::Other) continue;
            if (e.kind != ElemKind::Instance) {
                check.element(id, j);
            } else if (id == kRoot && names) {
                check.top_override_self(e);
            }
        }
        for (const ConnectDef& c : d.connects) {
            Sym dotted;
            if (c.alter != 0 || !maybe_taken(db, c)) continue;
            if (connect_problem(db, id, c, dotted) != ConnectProblem::TwoPorts) continue;
            check.errors.push_back(two_ports(db, id, c));
            ++counts.connect_ports;
        }
        if (const ConnectUnion* outcome = connect_outcome(db, id)) {
            for (const ConnectUnion::GroundLost& lost : outcome->ground_lost) {
                check.errors.push_back(ground_lost(db, id, d.connects[lost.statement], lost.kept));
                ++counts.connect_ground;
            }
        }
    }
    counts.forms = check.errors.size() - counts.connect_ports - counts.connect_ground;
    diags.insert(diags.end(), std::make_move_iterator(check.errors.begin()),
                 std::make_move_iterator(check.errors.end()));
    diags.insert(diags.end(), std::make_move_iterator(warnings.begin()),
                 std::make_move_iterator(warnings.end()));
    return counts;
}

} // namespace spice::query
