// The reading of the words after the nodes of R, C and L lines.
#include "query/rcl.h"

#include <algorithm>
#include <cstdint>
#include <string_view>
#include <utility>

#include "query/expr/parse.h"
#include "query/show.h"
#include "query/text.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::size_t;
using std::string;
using std::string_view;

constexpr size_t kNone = SIZE_MAX;

string no_card(string_view m) {
    return "no `.model " + string(m) + "` card is visible from the line";
}

// The reason of `R1 1 0 rval rmod`, `C1 1 0 cval cmod`
string name_then_model(ElemKind kind, string_view value, string_view model) {
    string start = ticked(value) + " is followed by the model name " + ticked(model) + ": HSPICE ";
    if (kind == ElemKind::Resistor) {
        return start + "reads " + ticked(value) +
               " as a third node and rejects the deck (golden `res_value_model`, "
               "`res_name_model`)";
    }
    return start + "does not read " + ticked(value) +
           " as the value; it uses a capacitance of 0 and warns (golden `cap_value_model`, "
           "`cap_name_model`)";
}

// The form of the words after the nodes
struct Form {
    enum class Kind : std::uint8_t {
        Plain,     // `R1 a b 2k`, `R1 a b r=2k`: the parameters as they are
        ModelCard, // `R1 a b rmod 2k`: the model, with its visible card, and the value
        ModelOnly, // `R1 a b rmod`: one bare name of a visible card; the value is the card's
        NoValue,
        // `R1 a b 'rval' r=5k`: quoted `text` is the value, `words` TC1, TC2
        QuotedValue,
        // `r6 6 0 rval r=5k`: a name with no card before `key=` is the value,
        // `words` TC1, TC2; `L1 a b lval lmod l=5n` also has the model `word`
        NameBeforeKey,
        ValueThenModel,     // `L1 a b 1n lmod` (also with `l=5n`), no card
        NameModel,          // `R1 1 0 rval rmod`: `word` of the visible `card`
        InductorValueModel, // `L1 a b lval lmod`: no card for `lval`; `word` is the model
        ShiftedTc,          // `R1 a 0 rval 0.004`: no card for `rval`; numbers are TCs
    };
    Kind kind = Kind::Plain;
    const ModelDef* card = nullptr;
    string text;
    std::vector<string_view> words;
    string_view word; // empty when the form has none
};

class RclLine {
  public:
    RclLine(const Database& db, ElemAt at)
        : db_(db), holder_(at.holder), e_(db.element(at)), params_(db.params_of(at)),
          file_(db.file_text(e_.loc.file)),
          key_(e_.kind == ElemKind::Resistor ? "r" : e_.kind == ElemKind::Capacitor ? "c" : "l") {
        Sym key;
        if (db.names.find(key_, key)) {
            for (size_t i = 0; i < params_.size() && value_ == kNone; ++i) {
                if (params_[i].name == key) value_ = i;
            }
        }
        std::uint32_t nodes_end = 0;
        if (db.rcl_end(at, nodes_end)) nodes_end_ = nodes_end;
        model_end_ = model_end();
    }

    RclReading read() const { return build(classify()); }

  private:
    using Kind = Form::Kind;

    string_view name(Sym sym) const { return db_.name(sym); }

    // Empty when none
    string_view model_name() const { return e_.model == kNoSym ? string_view() : name(e_.model); }

    const ModelDef* card(Sym model) const { return visible_model(db_, holder_, model); }

    const ModelDef* card_named(string_view word) const {
        Sym model;
        return db_.names.find(word, model) ? card(model) : nullptr;
    }

    // When the model word is the first word after the nodes
    // (`R1 a b rval 0.004 r=5k`)
    size_t model_end() const {
        TextRange token;
        if (e_.model == kNoSym || nodes_end_ == kNone ||
            !positional_token(file_, nodes_end_, token)) {
            return kNone;
        }
        string_view word = file_.substr(token.start, token.end - token.start);
        return equals_ignore_case(word, name(e_.model)) ? token.end : kNone;
    }

    // Empty when none
    string_view word_after(const ParamDef& p) const {
        if (!p.has_text) return {};
        string_view text = db_.file_text(p.text.file);
        size_t at = p.text.end;
        if (at < text.size() && text[at] == '\'') ++at;
        TextRange token;
        if (!token_at(text, at, token)) return {};
        return text.substr(token.start, token.end - token.start);
    }

    // When the next word at `at` is quoted (`R1 a b 'rval' r=5k`): its text
    // inside the quotes, on one line, and its end
    bool quoted_at(size_t at, string& text, size_t& end) const {
        TextRange token;
        if (!positional_token(file_, at, token)) return false;
        string_view word = file_.substr(token.start, token.end - token.start);
        if (!starts_with(word, '\'')) return false;
        word.remove_prefix(1);
        if (!word.empty() && word.back() == '\'') word.remove_suffix(1);
        text = one_line(word, true);
        end = token.end;
        return true;
    }

    // The text of `p` when it is one bare name (not quoted, not a number)
    string_view plain_word(const ParamDef& p) const {
        if (!p.has_text || p.has_num) return {};
        string_view text = db_.file_text(p.text.file);
        if (p.text.start > 0 && text[p.text.start - 1] == '\'') return {};
        string_view word = trim_end(trim_start(db_.text(p.text)));
        return is_one_name(word) ? word : string_view();
    }

    // `R1 a b 'rval' r=5k`: a quoted value that `key=` replaced in the
    // parameters, right after the nodes or after a visible card's name
    // (`R1 a b rmod 'rval' r=5k`); an L line can have its model after it.
    bool quoted_value(string& text, size_t& end) const {
        if (!written_with_key(db_, params_[value_])) return false;
        if (e_.model != kNoSym && model_end_ != kNone) {
            // A first name with no visible card is the value.
            return card(e_.model) != nullptr && quoted_at(model_end_, text, end);
        }
        if (e_.model != kNoSym && e_.kind != ElemKind::Inductor) return false;
        return nodes_end_ != kNone && quoted_at(nodes_end_, text, end);
    }

    Form classify() const {
        Form form;
        auto is = [&form](Kind kind) {
            form.kind = kind;
            return form;
        };
        if (value_ == kNone) return is(Kind::NoValue);
        const ParamDef& v = params_[value_];
        size_t end = 0;
        if (quoted_value(form.text, end)) {
            form.words = positional_words(file_, end, 4);
            // `L1 a b 'lval' lmod l=5n`: the value, then the model
            if (e_.model != kNoSym && model_end_ == kNone && !form.words.empty() &&
                equals_ignore_case(form.words[0], name(e_.model))) {
                form.words.erase(form.words.begin());
            }
            return is(Kind::QuotedValue);
        }
        const bool with_key = written_with_key(db_, v);
        if (e_.model == kNoSym) {
            string_view word = with_key ? string_view() : plain_word(v);
            form.card = word.empty() ? nullptr : card_named(word);
            return is(form.card != nullptr ? Kind::ModelOnly : Kind::Plain);
        }
        form.card = card(e_.model);
        if (form.card != nullptr) return is(Kind::ModelCard);
        if (with_key) {
            // `L1 a b 1n lmod l=5n`: `l=` replaces the number before the model
            if (model_end_ == kNone) return is(Kind::ValueThenModel);
            return name_before_key_form();
        }
        // `L1 a b 1n lmod`: the value, then the model
        if (equals_ignore_case(word_after(v), name(e_.model))) return is(Kind::ValueThenModel);
        form.word = plain_word(v);
        if (form.word.empty()) return is(Kind::ShiftedTc);
        if (e_.kind == ElemKind::Inductor) return is(Kind::InductorValueModel);
        form.card = card_named(form.word);
        return is(form.card != nullptr ? Kind::NameModel : Kind::ShiftedTc);
    }

    // `r6 6 0 rval r=5k`: HSPICE uses the name and not the `r=`.
    Form name_before_key_form() const {
        Form form;
        form.kind = Kind::NameBeforeKey;
        form.words = positional_words(file_, model_end_, 4);
        string_view first = !form.words.empty() && is_one_name(form.words[0]) ? form.words[0] : "";
        if (first.empty()) return form;
        const ModelDef* first_card = card_named(first);
        if (e_.kind != ElemKind::Inductor) {
            if (first_card == nullptr) return form;
            form.kind = Kind::NameModel;
            form.words.clear();
        } else {
            // `L1 a b lval lmod l=5n`: the value, then the model
            form.words.erase(form.words.begin());
        }
        form.word = first;
        form.card = first_card;
        return form;
    }

    RclItem param_item(const ParamDef& p) const {
        RclItem item;
        item.name = string(name(p.name));
        item.sym = p.name;
        item.param = &p;
        return item;
    }

    // `item_name` is a lower-case built-in name.
    RclItem named_item(const char* item_name, const ParamDef& p) const {
        RclItem item;
        item.name = item_name;
        db_.names.find(item_name, item.sym);
        item.param = &p;
        return item;
    }

    RclItem word_item(RclItem item, string word) const {
        item.source = RclItem::Source::Word;
        item.param = nullptr;
        item.text = std::move(word);
        item.loc = params_[value_].loc;
        return item;
    }

    RclItem named_word(const char* item_name, string word) const {
        RclItem item;
        item.name = item_name;
        db_.names.find(item_name, item.sym);
        return word_item(std::move(item), std::move(word));
    }

    static void fail(RclItem& item, string why, const ParamDef* p) {
        item.source = RclItem::Source::Fail;
        item.text = std::move(why);
        item.param = p;
    }

    RclReading build(const Form& form) const {
        RclReading r;
        for (const ParamDef& p : params_) r.items.push_back(param_item(p));
        r.model = e_.model;
        switch (form.kind) {
        case Kind::Plain: break;
        case Kind::ModelCard: r.items[value_].caveats.push_back(model_caveat(*form.card)); break;
        case Kind::ModelOnly:
            r.model = form.card->name;
            fail(r.items[value_], model_only(*form.card), &params_[value_]);
            break;
        case Kind::NoValue: {
            if (e_.model != kNoSym) r.caveats.push_back(no_card(model_name()));
            RclItem none;
            none.name = key_;
            db_.names.find(key_, none.sym);
            fail(none, "the line has no value", nullptr);
            r.items.insert(r.items.begin(), std::move(none));
            break;
        }
        case Kind::QuotedValue: read_quoted_value(form, r); break;
        case Kind::NameBeforeKey: read_name_before_key(form, r); break;
        case Kind::ValueThenModel: r.caveats.push_back(no_card(model_name())); break;
        case Kind::NameModel: {
            r.model = form.card->name;
            string why = name_then_model(e_.kind, model_name(), form.word);
            if (e_.kind == ElemKind::Resistor) r.rejected = why;
            fail(r.items[value_], std::move(why), &params_[value_]);
            break;
        }
        case Kind::InductorValueModel: read_inductor_value_model(form, r); break;
        case Kind::ShiftedTc:
            r.model = kNoSym;
            r.items = shifted_tc();
            break;
        }
        // The value has a fixed name, however the deck spells `r=`.
        Sym key;
        if (db_.names.find(key_, key)) {
            for (RclItem& item : r.items) {
                if (item.sym == key) item.name = key_;
            }
        }
        return r;
    }

    void read_name_before_key(const Form& form, RclReading& r) const {
        std::vector<string> why;
        why.push_back(before_key_why(model_name(), form.words, false));
        r.model = kNoSym;
        if (!form.word.empty()) {
            if (form.card != nullptr) r.model = form.card->name;
            why.push_back(ticked(form.word) + " after it is the model, as in `L1 1 2 1n lmod` "
                                              "(golden `ind_value_model`)");
            r.caveats.push_back(form.card != nullptr ? model_caveat(*form.card)
                                                     : no_card(form.word));
        }
        r.items = name_before_key(model_name(), form.words, std::move(why));
    }

    void read_inductor_value_model(const Form& form, RclReading& r) const {
        string_view mname = model_name();
        RclItem& value = r.items[value_];
        value = word_item(param_item(params_[value_]), string(mname));
        value.caveats.push_back(
            ticked(mname) + " names no visible `.model` card, so it is read as the value and " +
            ticked(form.word) +
            " as the model, as in `L1 1 2 1n lmod` (golden `ind_value_model`; with a parameter "
            "name as the value, golden `ind_name_model`)");
        r.model = kNoSym;
        db_.names.find(form.word, r.model);
        const ModelDef* found = r.model == kNoSym ? nullptr : card(r.model);
        if (found != nullptr) {
            value.caveats.push_back(model_caveat(*found));
        } else {
            r.caveats.push_back(no_card(form.word));
        }
    }

    // `R1 a b 'rval' r=5k`
    void read_quoted_value(const Form& form, RclReading& r) const {
        std::vector<string> why;
        why.push_back(before_key_why(form.text, form.words, true));
        if (e_.model != kNoSym) {
            string_view mname = model_name();
            if (model_end_ != kNone) {
                why.push_back(ticked(mname) +
                              " before it is the model, as in `R1 1 0 rmod 2k` (golden "
                              "`res_model`); a quoted value after a model name, then the `" +
                              key_ + "=`, was not probed");
            } else {
                why.push_back(ticked(mname) +
                              " after it is the model, as in `L1 1 2 1n lmod` (golden "
                              "`ind_value_model`); with a quoted value this was not probed");
            }
            const ModelDef* found = card(e_.model);
            r.caveats.push_back(found != nullptr ? model_caveat(*found) : no_card(mname));
        }
        r.items = name_before_key(form.text, form.words, std::move(why));
    }

    string model_caveat(const ModelDef& card) const {
        string caveat = "the element has the model " + ticked(name(card.name)) + " (`.model` at " +
                        loc_text(db_, card.loc) +
                        "): some parameters of the card (a scale, a TC) can change the effective "
                        "value, and this value does not use them (resolve_model gives the card's "
                        "parameters)";
        for (const ModelDef& other : db_.def(kRoot).models) {
            if (other.name != card.name || other.alter == 0) continue;
            caveat += ". `.alter #" + std::to_string(other.alter) + "` at " +
                      loc_text(db_, other.loc) +
                      " defines the model again (this is the first run)";
        }
        return caveat;
    }

    // Why the value of `R1 a b rmod` (`rmod` a visible card) is not known
    string model_only(const ModelDef& card) const {
        string model = string(name(card.name));
        return ticked(model) + " is a model (`.model " + model + " " + string(name(card.kind)) +
               "` at " + loc_text(db_, card.loc) +
               "): the value comes from the model card, which this query does not read "
               "(resolve_model gives the card's parameters)";
    }

    // The caveat on `value` right after the nodes and before the `key=`, with
    // `tcs` between. `quoted`: a quoted expression; else a name with no card.
    string before_key_why(string_view value, const std::vector<string_view>& tcs,
                          bool quoted) const {
        const ParamDef& v = params_[value_];
        string key = string(name(v.name));
        string kv = "`" + key + "=" + param_shown(db_, v) + "`";
        string why;
        if (quoted) {
            why = "the quoted expression `'" + string(value) +
                  "'` in the place of the value is the value: HSPICE uses it and not the " + kv +
                  " after it, on R, C and L lines (golden `rcl_quoted_sticky_local`, "
                  "`rcl_quoted_more`); a number there gives the " +
                  kv + " value (golden `elem_dup_kw`)";
        } else {
            why = ticked(value) +
                  " names no visible `.model` card, so it is read as the value: HSPICE uses it "
                  "and not the " +
                  kv +
                  " after it (golden `rcl_kw_after_more`: `r6 6 0 rval r=5k` gives 2k; a number "
                  "before `r=` gives the `r=` value, golden `elem_dup_kw`)";
        }
        if (!tcs.empty()) {
            why += quoted ? ". The numbers after it are TC1 and TC2, as after a name (golden "
                            "`rcl_tc_kw_after`; not probed after a quoted expression)"
                          : ". The numbers after the name are TC1 and TC2 (golden "
                            "`rcl_tc_kw_after`)";
        }
        if (tcs.size() > 2) {
            why += ". The third number after the value (" + ticked(tcs[2]) +
                   ") has no place and is not used";
        }
        if (e_.kind != ElemKind::Resistor && !quoted) {
            why += ". A name before the `" + key + "=` was probed for R only";
        }
        return why;
    }

    struct Tcs {
        Sym tc1 = kNoSym;
        Sym tc2 = kNoSym;

        bool has(const ParamDef& p) const { return is(p, tc1) || is(p, tc2); }
        static bool is(const ParamDef& p, Sym tc) { return tc != kNoSym && p.name == tc; }
    };

    Tcs tcs() const {
        Tcs found;
        db_.names.find("tc1", found.tc1);
        db_.names.find("tc2", found.tc2);
        return found;
    }

    // The last parameter `tc` written with its key or (`!with_key`) bare
    const ParamDef* last_tc(Sym tc, bool with_key) const {
        const ParamDef* found = nullptr;
        for (const ParamDef& p : params_) {
            if (Tcs::is(p, tc) && written_with_key(db_, p) == with_key) found = &p;
        }
        return found;
    }

    const ParamDef* first_bare_tc(Sym tc) const {
        for (const ParamDef& p : params_) {
            if (Tcs::is(p, tc) && !written_with_key(db_, p)) return &p;
        }
        return nullptr;
    }

    // `R1 a b rval 0.004 1e-5 r=5k` (no card for `rval`), or a quoted value:
    // `value` is the value and `words` TC1, TC2; a `tc1=` or `tc2=` wins over
    // the word in its place.
    std::vector<RclItem> name_before_key(string_view value, const std::vector<string_view>& words,
                                         std::vector<string> caveats) const {
        const Tcs tc = tcs();
        std::vector<RclItem> items;
        items.reserve(params_.size() + 2);
        for (size_t i = 0; i < params_.size(); ++i) {
            const ParamDef& p = params_[i];
            if (i != value_) {
                if (!tc.has(p)) items.push_back(param_item(p));
                continue;
            }
            items.push_back(word_item(param_item(p), string(value)));
            items.back().caveats = std::move(caveats);
            const std::pair<Sym, const char*> places[] = {{tc.tc1, "tc1"}, {tc.tc2, "tc2"}};
            for (size_t k = 0; k < 2; ++k) {
                if (const ParamDef* keyed = last_tc(places[k].first, true)) {
                    items.push_back(param_item(*keyed));
                } else if (k < words.size()) {
                    // A quoted word can go on on a `+` line.
                    items.push_back(named_word(places[k].second, one_line(words[k], false)));
                }
            }
        }
        return items;
    }

    // `R1 a 0 rval 0.004 1e-5`, no card for `rval` (lowered as model `rval`,
    // value `0.004`, `tc1` `1e-5`): the value is `rval`, then TC1, TC2. A
    // `tc1=` or `tc2=` wins over the number in its place; the lowering keeps
    // only the keyword then, so the number after the value is read again.
    std::vector<RclItem> shifted_tc() const {
        const Tcs tc = tcs();
        const ParamDef& v = params_[value_];
        string_view mname = model_name();
        const ParamDef* keyed1 = last_tc(tc.tc1, true);
        const ParamDef* keyed2 = last_tc(tc.tc2, true);
        // The number after the value: the bare `tc1`, else the word on the line
        const ParamDef* second = first_bare_tc(tc.tc1);
        string_view second_word = second == nullptr ? number_word_after(v) : string_view();
        const ParamDef* third = first_bare_tc(tc.tc2);
        string why = ticked(mname) +
                     " names no visible `.model` card, so it is read as the value and " +
                     ticked(param_shown(db_, v)) +
                     " as TC1, as in `R1 1 0 1k 0.004` (golden `res_tc_positional`, "
                     "`cl_tc_positional`; with a parameter name as the value, golden "
                     "`rcl_param_tc`, `rcl_name_first_cl`)";
        if (third != nullptr) {
            why += ". The third number after the value (" + ticked(param_shown(db_, *third)) +
                   ") has no place and is not used";
        }
        std::vector<RclItem> items;
        items.reserve(params_.size() + 1);
        for (size_t i = 0; i < params_.size(); ++i) {
            const ParamDef& p = params_[i];
            if (i != value_) {
                if (!tc.has(p)) items.push_back(param_item(p));
                continue;
            }
            items.push_back(word_item(param_item(v), string(mname)));
            items.back().caveats.push_back(why);
            items.push_back(keyed1 != nullptr ? param_item(*keyed1) : named_item("tc1", v));
            if (keyed2 != nullptr) {
                items.push_back(param_item(*keyed2));
            } else if (second != nullptr) {
                items.push_back(named_item("tc2", *second));
            } else if (!second_word.empty()) {
                items.push_back(named_word("tc2", string(second_word)));
            }
        }
        return items;
    }

    // The word after `p` when it is a signed or unsigned number
    string_view number_word_after(const ParamDef& p) const {
        string_view word = word_after(p);
        string_view digits = word;
        if (starts_with(digits, '-') || starts_with(digits, '+')) digits.remove_prefix(1);
        Expr expr;
        ExprError error;
        bool number = parse_expr(digits, expr, error) && expr.kind == Expr::Kind::Num;
        return number ? word : string_view();
    }

    const Database& db_;
    DefId holder_;
    const Element& e_;
    View<ParamDef> params_;
    string_view file_; // the text of the file of the line
    const char* key_;  // the name of the value: `r`, `c` or `l`
    size_t value_ = kNone;     // in `params_`
    size_t nodes_end_ = kNone; // the end of the second node
    size_t model_end_ = kNone; // see `model_end()`
};

} // namespace

bool is_rcl(ElemKind kind) {
    return kind == ElemKind::Resistor || kind == ElemKind::Capacitor ||
           kind == ElemKind::Inductor;
}

RclReading read_rcl(const Database& db, ElemAt at) { return RclLine(db, at).read(); }

std::vector<NameText> shown_params(const Database& db, const RclReading& reading,
                                   std::vector<string>& why) {
    std::vector<NameText> params;
    for (const RclItem& item : reading.items) {
        switch (item.source) {
        case RclItem::Source::Param:
            params.push_back({item.name, param_shown(db, *item.param)});
            break;
        case RclItem::Source::Word: params.push_back({item.name, item.text}); break;
        case RclItem::Source::Fail:
            why.push_back(item.text);
            if (item.param != nullptr) params.push_back({item.name, param_shown(db, *item.param)});
            break;
        }
    }
    return params;
}

Sym elem_model(const Database& db, DefId holder, size_t index) {
    const ElemAt at{holder, static_cast<std::uint32_t>(index)};
    const Element& e = db.element(at);
    return is_rcl(e.kind) && e.model != kNoSym ? read_rcl(db, at).model : e.model;
}

const ModelDef* visible_model(const Database& db, DefId def, Sym name) {
    for (DefId at = def;;) {
        const Def& d = db.def(at);
        for (const ModelDef& card : d.models) {
            if (card.name == name && card.alter == 0) return &card;
        }
        if (at == kRoot) return nullptr;
        at = d.parent == kNoDef ? kRoot : d.parent;
    }
}

bool written_with_key(const Database& db, const ParamDef& p) {
    return p.has_text && after_eq(db.file_text(p.text.file), p.text.start);
}

} // namespace spice::query
