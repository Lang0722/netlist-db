// The pins and parameters of an element line, added to `Def::pins` and
// `Def::element_params`.
#include <algorithm>

#include "element/shared.h"
#include "query/old/lower/lowering.h"
#include "text/chars.h"

namespace spice::query::old {

namespace {

using std::string_view;

// The values after a MOSFET model name, in order (golden `mos_positional`,
// `mos_positional_all`)
constexpr string_view kMosValues[] = {"l", "w", "ad", "as", "pd", "ps", "nrd", "nrs"};

TextRef text_ref(std::uint32_t file, std::size_t start, std::size_t end) {
    // (`load` checked that every file is shorter than 4 GiB)
    return TextRef{file, static_cast<std::uint32_t>(start), static_cast<std::uint32_t>(end)};
}

} // namespace

void Lowering::pin(Span node, const Place& at) {
    Sym name = intern(node, at);
    def(at).pins.push_back(name);
}

void Lowering::add_key_value(const KeyValue& param, const Place& at) {
    ParamDef p = key_value(param, at);
    def(at).element_params.push_back(p);
}

void Lowering::key_values(const std::vector<KeyValue>& params, const Place& at) {
    for (const KeyValue& param : params) add_key_value(param, at);
}

// The built-in name `key`, spelled as the deck writes it right before the
// value at `value_at` (`R=1k`; also `DC 1` when `need_equals` is false)
Sym Lowering::key_sym(string_view key, std::size_t value_at, bool need_equals, const Place& at) {
    string_view written = keyword_before(text(at), value_at, key, need_equals);
    return written.empty() ? db_.names.builtin(key) : db_.names.intern(written);
}

void Lowering::positional(std::initializer_list<string_view> names,
                          const std::vector<TextValue>& values, const Place& at) {
    std::size_t count = std::min(names.size(), values.size());
    for (std::size_t k = 0; k < count; ++k) positional(names.begin()[k], values[k], at);
}

// `OFF` or a lone `+` on a MOSFET line takes a place and gives no value, and
// so does a parameter between the values (an empty text).
void Lowering::positional(string_view name, const TextValue& value, const Place& at) {
    if (value.text.len == 0 || gives_no_value(text(value.text, at))) return;
    token(db_.names.builtin(name), value, at);
}

// Keeps the token as written
void Lowering::token(Sym name, const TextValue& value, const Place& at) {
    if (!value.value.is_number()) {
        ParamDef p = value_param(name, value.value, value.text.line, false, 0, at);
        def(at).element_params.push_back(p);
        return;
    }
    ParamDef p;
    p.name = name;
    p.has_text = true;
    p.text = text_ref(at.file, value.text.start, value.text.end());
    p.has_num = true;
    p.num = value.value.as_number();
    p.loc = loc(at, value.text.line);
    p.alter = alter_;
    def(at).element_params.push_back(p);
}

// The parser keeps only the winning value (the last `key=`, else the value
// after the nodes), and not the text of a number. So the text is looked for
// after the winning `key=`, else after the nodes, else after the model name.
// The name keeps the first spelling of `key=` (`R1 a b R=1k r=2k` gives `R`),
// else the spelling before the value, else the built-in one.
void Lowering::rcl_value(const Passive& line, string_view key, const Place& at) {
    const Value& value = line.value;
    if (!value.is_set()) return;
    const string_view file_text = text(at);
    const std::size_t nodes_end = line.n2.end();
    const std::size_t words_start = line.model.is_set() ? line.model.end() : nodes_end;

    Keywords keys;
    bool has_keys = false;
    TextRange token;
    bool found = false; // the text of the number
    if (value.is_number()) {
        double number = value.as_number();
        has_keys = keywords(file_text, words_start, key, keys);
        found = (has_keys && number_token(file_text, keys.last_value, number, token)) ||
                number_token(file_text, nodes_end, number, token) ||
                (line.model.is_set() && number_token(file_text, line.model.end(), number, token));
    } else if (!keyword_before(file_text, value.text().start, key, true).empty()) {
        has_keys = keywords(file_text, words_start, key, keys);
    }

    Sym name;
    if (has_keys) {
        name = db_.names.intern(
            file_text.substr(keys.first_key.start, keys.first_key.end - keys.first_key.start));
    } else if (found) {
        name = key_sym(key, token.start, true, at);
    } else if (value.is_expr()) {
        name = key_sym(key, value.text().start, true, at);
    } else {
        name = db_.names.builtin(key);
    }

    if (!found) {
        ParamDef p = value_param(name, value, line.name.line, false, 0, at);
        def(at).element_params.push_back(p);
        return;
    }
    string_view before = file_text.substr(nodes_end, token.start - nodes_end);
    ParamDef p;
    p.name = name;
    p.has_text = true;
    p.text = text_ref(at.file, token.start, token.end);
    p.has_num = true;
    p.num = value.as_number();
    p.loc = loc(at, line.n2.line + static_cast<std::uint32_t>(
                                       std::count(before.begin(), before.end(), '\n')));
    p.alter = alter_;
    def(at).element_params.push_back(p);
}

// An empty place stands for the next `key=value`. HSPICE assigns plain
// numbers first, then expressions, so a number gives way to an expression
// of its name. With `.option wl`, the first value is W.
void Lowering::mosfet_values(const Mosfet& m, const Place& at) {
    const std::size_t places = std::min(m.positional.size(), std::size(kMosValues));
    auto name_at = [&](std::size_t place) {
        return mos_.wl && place < 2 ? kMosValues[1 - place] : kMosValues[place];
    };
    auto key_of = [&](const KeyValue& param) { return text(param.key, at); };
    auto has_expr = [&](string_view name) {
        for (std::size_t place = 0; place < places; ++place) {
            const TextValue& value = m.positional[place];
            if (value.value.is_expr() && value.text.len != 0 &&
                !gives_no_value(text(value.text, at)) && equals_ignore_case(name_at(place), name)) {
                return true;
            }
        }
        return std::any_of(m.params.begin(), m.params.end(), [&](const KeyValue& param) {
            return param.value.is_expr() && equals_ignore_case(key_of(param), name);
        });
    };
    auto add_param = [&](const KeyValue& param) {
        if (param.value.is_expr() || !has_expr(key_of(param))) add_key_value(param, at);
    };

    std::size_t next_param = 0;
    for (std::size_t place = 0; place < places; ++place) {
        const TextValue& value = m.positional[place];
        if (value.text.len == 0) {
            if (next_param < m.params.size()) add_param(m.params[next_param++]);
        } else if (value.value.is_expr() || !has_expr(name_at(place))) {
            positional(name_at(place), value, at);
        }
    }
    for (; next_param < m.params.size(); ++next_param) add_param(m.params[next_param]);
}

// `dc`, the function by its name as written, `ac`, `acphase`, then the
// parameters
void Lowering::source_values(const Source& source, const Place& at) {
    if (source.dc.is_set()) {
        token(key_sym("dc", source.dc.text.start, false, at), source.dc, at);
    }
    if (source.func_name.is_set()) {
        ParamDef p;
        p.name = intern(source.func_name, at);
        p.has_text = true;
        p.text = text_ref(at.file, source.func_text.start, source.func_text.end());
        p.loc = loc(at, source.func_text.line);
        p.alter = alter_;
        def(at).element_params.push_back(p);
    }
    if (source.ac_mag.is_set()) {
        token(key_sym("ac", source.ac_mag.text.start, false, at), source.ac_mag, at);
    }
    if (source.ac_phase.is_set()) token(db_.names.builtin("acphase"), source.ac_phase, at);
    key_values(source.params, at);
}

} // namespace spice::query::old
