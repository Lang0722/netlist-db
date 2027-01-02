#include "query/patterns.h"

#include <algorithm>
#include <cstdint>
#include <string_view>
#include <unordered_map>

#include "query/number_blocks.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::size_t;
using std::string;
using std::string_view;
using Values = std::vector<std::int64_t>;

// Of a number that is counted with: products of two are in the range. A longer one is text.
constexpr size_t kMostDigits = 9;
constexpr size_t kFewestNames = 3; // that become one
constexpr char kNumber = '\x01';   // in a shape: a number
constexpr char kTextEnd = '\x02';  // in a shape: the end of a text

// The numbers of texts, in one list
struct Numbers {
    Values values;
    std::vector<std::int8_t> digits; // as written; less than 0: a zero is the first of them

    // Adds those of `text`, and to `shape` the text around them
    void read(string_view text, string& shape) {
        for (size_t k = 0; k < text.size();) {
            size_t end = k;
            while (end < text.size() && is_ascii_digit(text[end])) ++end;
            if (end == k || end - k > kMostDigits) {
                shape.append(text, k, std::max<size_t>(end - k, 1));
                k = std::max(end, k + 1);
                continue;
            }
            std::int64_t value = 0;
            for (size_t d = k; d < end; ++d) value = 10 * value + (text[d] - '0');
            const auto count = static_cast<std::int8_t>(end - k);
            shape.push_back(kNumber);
            values.push_back(value);
            const bool is_padded = count > 1 && text[k] == '0';
            digits.push_back(is_padded ? static_cast<std::int8_t>(-count) : count);
            k = end;
        }
        shape.push_back(kTextEnd);
    }
};

size_t width(std::int8_t digits) { return static_cast<size_t>(digits < 0 ? -digits : digits); }

string with_digits(std::int64_t value, size_t digits) {
    string text = std::to_string(value);
    if (text.size() < digits) text.insert(0, digits - text.size(), '0');
    return text;
}

// Numbers as a list: `0..3,7,9..15..2`, `31..0`. Each one is `first` + `by` * an offset.
string pieces(const Values& offsets, std::int64_t first, std::int64_t by, size_t digits) {
    string text;
    const auto value = [&](size_t k) { return with_digits(first + by * offsets[k], digits); };
    for (size_t k = 0; k < offsets.size();) {
        size_t end = k + 1;
        const std::int64_t gap = end < offsets.size() ? by * (offsets[end] - offsets[k]) : 0;
        while (end < offsets.size() && by * (offsets[end] - offsets[end - 1]) == gap) ++end;
        if (k > 0) text += ',';
        text += value(k);
        // `7,8` and `2,7,12`: a range is for more numbers.
        const bool is_next = gap == 1 || gap == -1;
        const bool is_all = k == 0 && end == offsets.size();
        const bool is_range = end - k >= (is_next ? 3 : 4) || (is_next && is_all);
        if (gap == 0 || !is_range) {
            ++k;
            continue;
        }
        text += ".." + value(end - 1);
        if (!is_next) text += ".." + std::to_string(gap);
        k = end;
    }
    return text;
}

// The rows of one shape
struct Group {
    string shape;
    std::vector<size_t> rows;    // in the list that was given
    std::vector<bool> is_padded; // `b08`, `b10`: the numbers of this place have a width
};

// The numbers of a block as expressions of its variables
class Writer {
  public:
    // `values`, `digits`: of its first row
    Writer(const Group& group, const NumberBlock& block, const std::int64_t* values,
           const std::int8_t* digits)
        : group_(group), dimensions_(block.dimensions), values_(values), digits_(digits),
          starts_(block.dimensions.size(), 0) {
        for (size_t d = 0; d < starts_.size(); ++d) starts_[d] = start_of(d);
    }

    // The texts of the row. `has_ranges`: each number that changes is a range.
    std::vector<string> texts(bool has_ranges) const {
        std::vector<string> texts(1);
        size_t place = 0;
        bool is_inside = false; // of braces, where a pair pattern has its range
        for (const char c : group_.shape) {
            if (c == kNumber) {
                const size_t d = has_ranges ? only_dimension(place) : kNone;
                texts.back() += d == kNone ? expression(place, is_inside)
                                           : "{" + list(d, place) + "}";
                ++place;
            } else if (c == kTextEnd) {
                texts.emplace_back();
            } else {
                if (c == '{') is_inside = true;
                if (c == '}') is_inside = false;
                texts.back().push_back(c);
            }
        }
        texts.pop_back();
        return texts;
    }

    // `i=0..9, j=0..3,7,9`
    string range() const {
        string text;
        for (size_t d = 0; d < dimensions_.size(); ++d) {
            if (d > 0) text += ", ";
            text += variable(d);
            text += '=' + pieces(dimensions_[d].offsets, starts_[d], 1, 0);
        }
        return text;
    }

    // Whether each variable changes one number, and each number has one
    bool is_product() const {
        for (size_t d = 0; d < dimensions_.size(); ++d) {
            size_t uses = 0;
            for (size_t place = 0; place < group_.is_padded.size(); ++place) {
                if (step(d, place) == 0) continue;
                if (only_dimension(place) != d || step(d, place) < 0) return false;
                ++uses;
            }
            if (uses != 1) return false;
        }
        return true;
    }

  private:
    static constexpr size_t kNone = ~size_t{0};

    static string variable(size_t d) { return string(1, static_cast<char>('i' + d)); }
    std::int64_t step(size_t d, size_t place) const { return dimensions_[d].step[place]; }

    // The one that changes the number, or kNone when there are more or none
    size_t only_dimension(size_t place) const {
        size_t only = kNone;
        for (size_t d = 0; d < dimensions_.size(); ++d) {
            if (step(d, place) == 0) continue;
            if (only != kNone) return kNone;
            only = d;
        }
        return only;
    }

    string list(size_t d, size_t place) const {
        return pieces(dimensions_[d].offsets, values_[place], step(d, place),
                      group_.is_padded[place] ? width(digits_[place]) : 0);
    }

    // What is left of the number without the variables
    std::int64_t constant(size_t place) const {
        std::int64_t constant = values_[place];
        for (size_t d = 0; d < dimensions_.size(); ++d) constant -= step(d, place) * starts_[d];
        return constant;
    }

    // Where a variable starts: so that the most numbers are only `{i}` or `{8*i+j}`
    std::int64_t start_of(size_t d) {
        Values starts = {0};
        for (size_t place = 0; place < group_.is_padded.size(); ++place) {
            const std::int64_t by = step(d, place);
            if (by > 0 && only_dimension(place) == d && values_[place] % by == 0) {
                starts.push_back(values_[place] / by);
            }
        }
        std::int64_t best = 0;
        size_t least = ~size_t{0};
        for (const std::int64_t start : starts) {
            starts_[d] = start;
            size_t cost = 0;
            for (size_t place = 0; place < group_.is_padded.size(); ++place) {
                if (step(d, place) <= 0) continue;
                const std::int64_t rest = constant(place);
                cost += rest == 0 ? 0 : rest > 0 ? 2 : 3;
            }
            if (cost < least) least = cost, best = start;
        }
        return best;
    }

    // `{8*i+j+1}`: the variables that go up, then the constant, then those that go down
    string expression(size_t place, bool is_inside) const {
        string up, down;
        for (size_t d = 0; d < dimensions_.size(); ++d) {
            const std::int64_t by = step(d, place);
            if (by == 0) continue;
            const std::int64_t size = by < 0 ? -by : by;
            const string term = size == 1 ? variable(d) : std::to_string(size) + "*" + variable(d);
            if (by < 0) {
                down += "-" + term;
            } else {
                up += (up.empty() ? "" : "+") + term;
            }
        }
        if (up.empty() && down.empty()) return with_digits(values_[place], width(digits_[place]));
        string text = up;
        const std::int64_t rest = constant(place);
        if (up.empty()) {
            text = std::to_string(rest);
        } else if (rest != 0) {
            text += (rest > 0 ? "+" : "") + std::to_string(rest);
        }
        text += down;
        if (group_.is_padded[place]) text += ":0" + std::to_string(width(digits_[place]));
        return is_inside ? text : "{" + text + "}";
    }

    const Group& group_;
    const std::vector<Dimension>& dimensions_;
    const std::int64_t* values_;
    const std::int8_t* digits_;
    Values starts_; // of each variable
};

// Calls `f(first, block, writer)` for the blocks of all the rows: `first` is the first row of one.
template <class F>
void for_each_block(const std::vector<PatternRow>& rows, size_t fewest, F f) {
    Numbers numbers;
    std::vector<size_t> starts; // of the numbers of each row
    std::unordered_map<string, size_t> known;
    std::vector<Group> groups;
    string shape;
    for (size_t k = 0; k < rows.size(); ++k) {
        starts.push_back(numbers.values.size());
        shape.clear();
        for (const string& text : rows[k].texts) numbers.read(text, shape);
        const size_t length = shape.size();
        shape += std::to_string(rows[k].kind);
        const auto [at, is_new] = known.try_emplace(shape, groups.size());
        if (is_new) {
            Group made;
            made.shape = shape.substr(0, length);
            made.is_padded.assign(numbers.values.size() - starts.back(), false);
            groups.push_back(std::move(made));
        }
        Group& group = groups[at->second];
        group.rows.push_back(k);
        for (size_t place = 0; place < group.is_padded.size(); ++place) {
            if (numbers.digits[starts.back() + place] < 0) group.is_padded[place] = true;
        }
    }
    for (const Group& group : groups) {
        // Of a place with a width, only numbers of the same one go together.
        const size_t places = group.is_padded.size();
        const auto padded = static_cast<size_t>(
            std::count(group.is_padded.begin(), group.is_padded.end(), true));
        NumberTable table(places + padded, padded);
        Values row;
        for (const size_t k : group.rows) {
            const auto first = numbers.values.begin() + static_cast<std::ptrdiff_t>(starts[k]);
            row.assign(first, first + static_cast<std::ptrdiff_t>(places));
            for (size_t place = 0; place < places; ++place) {
                if (!group.is_padded[place]) continue;
                row.push_back(static_cast<std::int64_t>(width(numbers.digits[starts[k] + place])));
            }
            table.add(row);
        }
        for (const NumberBlock& block : table.blocks(fewest)) {
            const size_t first = group.rows[block.first];
            f(first, block,
              Writer(group, block, numbers.values.data() + starts[first],
                     numbers.digits.data() + starts[first]));
        }
    }
}

} // namespace

std::vector<Pattern> patterns_of(const std::vector<PatternRow>& rows, size_t fewest) {
    std::vector<Pattern> patterns;
    for_each_block(rows, fewest, [&](size_t first, const NumberBlock& block, const Writer& writer) {
        Pattern pattern;
        pattern.first = first;
        if (block.dimensions.empty()) {
            pattern.texts = rows[first].texts;
        } else {
            pattern.texts = writer.texts(false);
            pattern.range = writer.range();
            pattern.count = block.rows();
        }
        patterns.push_back(std::move(pattern));
    });
    return patterns;
}

std::vector<string> name_patterns(const std::vector<string>& names) {
    std::vector<PatternRow> rows;
    rows.reserve(names.size());
    for (const string& name : names) rows.push_back(PatternRow{{name}, 0});
    std::vector<string> patterns;
    const auto add = [&](size_t first, const NumberBlock& block, const Writer& writer) {
        if (block.dimensions.empty()) {
            patterns.push_back(names[first]);
            return;
        }
        const bool has_ranges = writer.is_product();
        string text = writer.texts(has_ranges)[0];
        if (!has_ranges) text += " for " + writer.range();
        patterns.push_back(std::move(text));
    };
    for_each_block(rows, kFewestNames, add);
    return patterns;
}

// ------------------------------------------------------------------- pairs

namespace {

// Where a list does not go on by the same step; a longer one is more than one pair.
constexpr size_t kMostBreaks = 24;

// A name as its numbers and the text around them
struct Parts {
    string shape;
    Numbers numbers;

    explicit Parts(string_view name) { numbers.read(name, shape); }
};

// Names of one shape that differ in one number, which goes through a list
class NameList {
  public:
    explicit NameList(const Parts& first) : first_(first), last_(&first) {}

    // Whether the list can have `next` too. `adds` is then what `add` gets
    struct Step {
        size_t place = kNone; // of the number that changes in the list
        std::int64_t by = 0;
        bool is_padded = false;
        bool is_mixed = false; // not all numbers have as many digits
    };
    bool takes(const Parts& next, Step& step) const {
        step = step_;
        const Numbers& a = first_.numbers;
        const Numbers& b = next.numbers;
        for (size_t k = 0; k < a.values.size(); ++k) {
            if (k == step.place || (a.values[k] == b.values[k] && a.digits[k] == b.digits[k])) {
                continue;
            }
            if (step.place != kNone) return false;
            step.place = k;
            step.is_padded = a.digits[k] < 0;
        }
        if (step.place == kNone) return true;
        const size_t k = step.place;
        step.by = b.values[k] - last_->numbers.values[k];
        step.is_padded = step.is_padded || b.digits[k] < 0;
        step.is_mixed = step.is_mixed || width(a.digits[k]) != width(b.digits[k]);
        return !(step.is_padded && step.is_mixed);
    }
    // Whether the list goes on with it as before
    bool is_break(const Step& step) const { return step.by != step_.by; }

    void add(const Parts& next, const Step& step) {
        step_ = step;
        last_ = &next;
    }

    // The name with the numbers of all the names of the list, given in its order
    string text(const std::vector<const Parts*>& names) const {
        string text;
        size_t place = 0;
        for (const char c : first_.shape) {
            if (c == kTextEnd) break;
            if (c != kNumber) {
                text.push_back(c);
                continue;
            }
            const size_t digits = width(first_.numbers.digits[place]);
            if (place == step_.place) {
                Values values;
                for (const Parts* name : names) values.push_back(name->numbers.values[place]);
                text += "{" + pieces(values, 0, 1, step_.is_padded ? digits : 0) + "}";
            } else {
                text += with_digits(first_.numbers.values[place], digits);
            }
            ++place;
        }
        return text;
    }

  private:
    static constexpr size_t kNone = ~size_t{0};

    const Parts& first_;
    const Parts* last_;
    Step step_;
};

bool has_digit(string_view text) {
    return std::any_of(text.begin(), text.end(), [](char c) { return is_ascii_digit(c); });
}

} // namespace

std::vector<NamePair> pair_patterns(const std::vector<NamePair>& pairs) {
    const auto with_number = std::count_if(pairs.begin(), pairs.end(), [](const NamePair& pair) {
        return has_digit(pair.first);
    });
    if (static_cast<size_t>(with_number) < kFewestNames) return pairs;
    std::vector<Parts> names, nets;
    names.reserve(pairs.size());
    nets.reserve(pairs.size());
    // Those of one shape in their order: the pins of two buses can take turns.
    std::unordered_map<string, std::vector<size_t>> alike;
    for (size_t k = 0; k < pairs.size(); ++k) {
        names.emplace_back(pairs[k].first);
        nets.emplace_back(pairs[k].second);
        alike[names[k].shape + nets[k].shape].push_back(k);
    }
    std::vector<std::pair<size_t, NamePair>> made; // each in the place of its first pair
    for (const auto& [shape, group] : alike) {
        for (size_t k = 0; k < group.size();) {
            const size_t first = group[k];
            NameList name(names[first]), net(nets[first]);
            std::vector<const Parts*> all_names = {&names[first]};
            std::vector<const Parts*> all_nets = {&nets[first]};
            size_t breaks = 0;
            size_t end = k + 1;
            for (; end < group.size(); ++end) {
                const Parts& next_name = names[group[end]];
                const Parts& next_net = nets[group[end]];
                NameList::Step name_step, net_step;
                if (!name.takes(next_name, name_step) || !net.takes(next_net, net_step)) break;
                if (name.is_break(name_step) || net.is_break(net_step)) ++breaks;
                if (breaks > kMostBreaks) break;
                name.add(next_name, name_step);
                net.add(next_net, net_step);
                all_names.push_back(&next_name);
                all_nets.push_back(&next_net);
            }
            if (end - k < kFewestNames) {
                made.emplace_back(first, pairs[first]);
                ++k;
                continue;
            }
            made.emplace_back(first, NamePair{name.text(all_names), net.text(all_nets)});
            k = end;
        }
    }
    std::sort(made.begin(), made.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<NamePair> patterns;
    for (auto& [first, pair] : made) patterns.push_back(std::move(pair));
    return patterns;
}

} // namespace spice::query
