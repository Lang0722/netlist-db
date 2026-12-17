// The names that the analyses of the first run sweep (`.dc`, `sweep`,
// `data=` and the `.data` parameters). A swept name resolves to its deck
// value, its `.op` value, with a caveat.
#include <algorithm>
#include <cmath>

#include "query/old/expr/parse.h"
#include "query/old/lower/lowering.h"
#include "text/chars.h"

namespace spice::query::old {

namespace {

using std::string_view;

class Words {
  public:
    Words(const std::vector<Token>& tokens, string_view text) : tokens_(tokens), text_(text) {}

    std::size_t size() const { return tokens_.size(); }

    // Trimmed; empty for a number or a `key=value`
    string_view text(std::size_t i) const {
        if (i >= tokens_.size()) return {};
        const Token& token = tokens_[i];
        if (token.kind != Token::Kind::Value || !token.value.is_expr()) return {};
        return trim_end(trim_start(text_of(text_, token.value.text())));
    }

    bool is(std::size_t i, string_view keyword) const {
        return equals_ignore_case(text(i), keyword);
    }

    bool is_key_value(std::size_t i) const {
        return i < tokens_.size() && tokens_[i].kind == Token::Kind::KeyValue;
    }

    // A name that can be swept (a parameter, a source or `temp`), or empty
    string_view name(std::size_t i) const {
        string_view word = text(i);
        if (!is_one_name(word)) return {};
        bool keyword = is_one_of(word, {"sweep", "data", "monte", "optimize", "lin", "dec", "oct",
                                        "poi", "param", "list", "results", "model"});
        return keyword ? string_view() : word;
    }

    // The count after `poi`. False when not a whole number the line can hold.
    bool count(std::size_t i, std::size_t& n) const {
        if (i >= tokens_.size()) return false;
        const Token& token = tokens_[i];
        if (token.kind != Token::Kind::Value || !token.value.is_number()) return false;
        double x = token.value.as_number();
        if (std::trunc(x) != x || x < 0 || x > static_cast<double>(tokens_.size())) return false;
        n = static_cast<std::size_t>(x);
        return true;
    }

  private:
    const std::vector<Token>& tokens_;
    string_view text_;
};

// The first word, and the word after the values of the first sweep: three
// values (`.dc v1 0 1 0.1 v2 0 1 0.5`), `lin`/`dec`/`oct` and three values,
// `poi`, the count and the values, or `start=`, `stop=` and `step=`.
void dc_names(const Words& words, std::vector<string_view>& names) {
    std::size_t i = 0;
    for (int sweep = 0; sweep < 2; ++sweep) {
        string_view name = words.name(i);
        if (name.empty()) return;
        names.push_back(name);
        ++i;
        std::size_t points = 0;
        if (words.is(i, "lin") || words.is(i, "dec") || words.is(i, "oct")) {
            i += 4;
        } else if (words.is(i, "poi")) {
            if (!words.count(i + 1, points)) return;
            i += 2 + points;
        } else if (words.is_key_value(i)) {
            while (words.is_key_value(i)) ++i;
        } else {
            i += 3;
        }
    }
}

} // namespace

void Lowering::data_blocks(const Scope& scope, std::size_t first, std::size_t last,
                           const Place& at) {
    for (std::size_t k = first; k < last; ++k) {
        if (scope.order[k].kind != RecordKind::Data) continue;
        const Data& data = scope.data[scope.order[k].index];
        DataBlock block;
        block.name = intern(data.name, at);
        for (Span param : data.params) block.params.push_back(intern(param, at));
        for (const DataFile& file : data.files) {
            for (const auto& column : file.columns) {
                block.params.push_back(intern(column.first, at));
            }
        }
        block.loc = loc(at, data.name.line);
        data_blocks_.push_back(std::move(block));
    }
}

// Each analysis also sweeps the word after `sweep`
void Lowering::record_sweeps(const char* command, const Command& line, LocIdx place,
                             const Place& at) {
    Words words(line.tokens, text(at));
    std::vector<string_view> names;
    if (string_view(command) == "dc") dc_names(words, names);
    for (std::size_t i = 0; i < words.size(); ++i) {
        if (words.is(i, "sweep") && !words.name(i + 1).empty()) names.push_back(words.name(i + 1));
    }
    auto add = [&](string_view name, bool data_block) {
        Sweep sweep{db_.names.intern(name), data_block, command, place};
        bool seen = std::any_of(sweeps_.begin(), sweeps_.end(), [&](const Sweep& s) {
            return s.name == sweep.name && s.data_block == data_block && s.command == command &&
                   s.loc == place;
        });
        if (!seen) sweeps_.push_back(sweep);
    };
    for (string_view name : names) add(name, false);
    for (const Token& token : line.tokens) {
        bool data = token.kind == Token::Kind::KeyValue && token.value.is_expr() &&
                    equals_ignore_case(text(token.text, at), "data");
        if (data) add(trim_end(trim_start(text(token.value.text(), at))), true);
    }
}

// Sorted by name, then in line order
std::vector<Swept> Lowering::swept_names() const {
    std::vector<Swept> swept;
    for (const Sweep& sweep : sweeps_) {
        Swept s;
        s.command = sweep.command;
        s.loc = sweep.loc;
        if (!sweep.data_block) {
            s.name = sweep.name;
            swept.push_back(s);
            continue;
        }
        s.has_data = true;
        s.data_name = sweep.name;
        for (const DataBlock& block : data_blocks_) {
            if (block.name != sweep.name) continue;
            s.data_loc = block.loc;
            for (Sym param : block.params) {
                s.name = param;
                swept.push_back(s);
            }
        }
    }
    std::stable_sort(swept.begin(), swept.end(),
                     [](const Swept& a, const Swept& b) { return a.name < b.name; });
    return swept;
}

} // namespace spice::query::old
