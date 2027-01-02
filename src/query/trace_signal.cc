#include "query/trace_signal.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "query/patterns.h"
#include "query/show.h"
#include "query/signals.h"
#include "signal/trace.h"
#include "text/chars.h"
#include "text/natural_order.h"

namespace spice::query {

namespace {

using signal::Does;
using signal::Driver;
using signal::Input;
using signal::Net;
using signal::PinAt;
using signal::Place;
using signal::SignalEnd;
using signal::SignalStep;
using signal::Through;
using std::size_t;
using std::string;
using std::string_view;

constexpr std::uint32_t kDepth = 20;
constexpr size_t kMostPathNets = 2'000'000; // that a search between two nets looks at

// The steps as rows, and those that are alike as one
class Rows {
  public:
    // `has_all_inputs`: a row has each pin that the step follows, and not only the one of the trace
    Rows(SignalQuestion& question, bool has_all_inputs)
        : q_(question), has_all_inputs_(has_all_inputs) {}

    void add(const SignalStep& step) {
        // (an end says it)
        if (step.driver->inputs.empty()) return;
        rows_.push_back(row_of(step));
    }

    bool page(const Page& page, SignalTraceInfo& answer, QueryError& error) {
        std::vector<PatternRow> texts;
        texts.reserve(rows_.size());
        for (const SignalRow& row : rows_) texts.push_back(texts_of(row));
        const std::vector<Pattern> patterns = patterns_of(texts);
        PageRange range;
        if (!page_range(patterns.size(), page, range, error)) return false;
        answer.steps = paged<SignalRow>(range, page);
        for (size_t k = range.first; k < range.last; ++k) {
            answer.steps.items.push_back(with_texts(rows_[patterns[k].first], patterns[k]));
        }
        answer.all_steps = rows_.size();
        return true;
    }

  private:
    SignalRow row_of(const SignalStep& step) {
        const Driver& driver = *step.driver;
        SignalRow row;
        row.step = step.step;
        row.net = q_.name_of(step.net);
        row.is_register = step.is_register;
        if (q_.is_of_cell(driver.at)) {
            row.by = q_.line_path(driver.at);
            row.cell = q_.model_of(driver.at);
            row.pin = q_.pin_name(driver.at);
        } else {
            row.by = q_.path_of(driver.at.place);
            row.through = through(driver);
        }
        if (step.is_register) add_held(step.net, row);
        bool is_down = false, is_up = false;
        for (const Input& input : driver.inputs) {
            if (!has_all_inputs_ && input.net != step.from) continue;
            row.from.emplace_back(name_in(row, driver.at, input.at), q_.name_of(input.net));
            is_down = is_down || input.sense < 0;
            is_up = is_up || input.sense > 0;
        }
        row.from = pair_patterns(row.from);
        row.inverts = is_down && !is_up && !row.is_register;
        return row;
    }

    string through(const Driver& driver) const {
        const auto is_way = [](const Input& input) { return input.is_way; };
        switch (driver.through) {
        case Through::Gates:
            return std::all_of(driver.inputs.begin(), driver.inputs.end(), is_way) ? "resistors"
                                                                                   : "transistors";
        case Through::Pass:
            if (!driver.pass->gates.empty()) return "pass transistor";
            switch (q_.flat().table(driver.at.place).kinds[driver.at.line].does) {
            case Does::Hold: return "voltage source";
            case Does::Clamp: return "diode";
            default: return "resistor";
            }
        case Through::Follow: return "controlled source";
        case Through::Capacitor: return "capacitor";
        default: return string();
        }
    }

    // The other nets of a register whose parts are gates or transistors. (That of a flip-flop has
    // none: they are in the cell.)
    void add_held(Net net, SignalRow& row) {
        for (const Net other : q_.drivers().decide(net).loop) {
            if (other != net) row.holds.push_back(q_.name_of(other));
        }
        std::sort(row.holds.begin(), row.holds.end(),
                  [](const string& a, const string& b) { return compare_natural(a, b) < 0; });
    }

    // A pin as the row names it: of its cell, or of a device in the instance `row.by`
    string name_in(const SignalRow& row, const PinAt& at, const PinAt& pin) const {
        const bool is_here = pin.place == at.place;
        if (is_here && pin.line == at.line && !row.cell.empty()) return q_.pin_name(pin);
        if (is_here && row.cell.empty()) return q_.line_name(pin) + "." + q_.pin_name(pin);
        const string name = q_.name_of(pin);
        const string above = row.by + ".";
        return name.compare(0, above.size(), above) == 0 ? name.substr(above.size()) : name;
    }

    PatternRow texts_of(const SignalRow& row) {
        PatternRow made;
        made.texts = {row.net, row.by, row.pin};
        for (const auto& [pin, net] : row.from) {
            made.texts.push_back(pin);
            made.texts.push_back(net);
        }
        made.texts.insert(made.texts.end(), row.holds.begin(), row.holds.end());
        const string kind = std::to_string(row.step) + '\n' + row.cell + '\n' + row.through + '\n' +
                            (row.is_register ? 'r' : '-') + (row.inverts ? 'i' : '-') +
                            std::to_string(row.from.size());
        made.kind = kinds_.try_emplace(kind, kinds_.size()).first->second;
        return made;
    }

    static SignalRow with_texts(SignalRow row, const Pattern& pattern) {
        size_t k = 0;
        row.net = pattern.texts[k++];
        row.by = pattern.texts[k++];
        row.pin = pattern.texts[k++];
        for (auto& [pin, net] : row.from) {
            pin = pattern.texts[k++];
            net = pattern.texts[k++];
        }
        for (string& held : row.holds) held = pattern.texts[k++];
        row.range = pattern.range;
        row.count = pattern.count;
        return row;
    }

    SignalQuestion& q_;
    const bool has_all_inputs_;
    std::vector<SignalRow> rows_;
    std::map<string, size_t> kinds_;
};

const char* end_name(SignalEnd::Kind kind) {
    switch (kind) {
    case SignalEnd::Kind::Register: return "register";
    case SignalEnd::Kind::Source: return "source";
    case SignalEnd::Kind::Outside: return "port";
    case SignalEnd::Kind::Undriven: return "undriven";
    case SignalEnd::Kind::Constant: return "constant";
    case SignalEnd::Kind::Inside: return "inside";
    case SignalEnd::Kind::Unread: return "unread";
    case SignalEnd::Kind::Supply: return "supply";
    case SignalEnd::Kind::Unknown: return "unknown";
    case SignalEnd::Kind::Depth: return "depth";
    }
    return "";
}

// A source by its name, a pin of an instance, or else the net
string place_of(const SignalQuestion& q, const SignalEnd& end) {
    if (!end.has_pin) return q.name_of(end.net);
    if (end.kind == SignalEnd::Kind::Source) return q.line_path(end.pin);
    const bool is_pin = end.kind == SignalEnd::Kind::Unknown || q.is_of_cell(end.pin);
    return is_pin ? q.name_of(end.pin) : q.name_of(end.net);
}

// Why an X line of the subckt makes no instance
string why_unknown(const Circuit& circuit, const string& subckt) {
    const auto is_missing = [&](const ElabProblem& problem) {
        if (problem.kind != ElabProblem::Kind::MissingSubckt || problem.line == nullptr)
            return false;
        const ElementLine& line = *problem.line;
        return equals_ignore_case(line.text(line.subckt_call().subckt), subckt);
    };
    const bool is_any = std::any_of(circuit.problems.begin(), circuit.problems.end(), is_missing);
    return (is_any ? "the deck has no subckt " + ticked(subckt)
                   : "a line that calls " + ticked(subckt) +
                         " makes no instance (query `diagnostics`)") +
           ", so nothing tells what it does to its pins";
}

void add_ends(SignalQuestion& q, const std::vector<SignalEnd>& ends, SignalTraceInfo& answer) {
    std::map<SignalEnd::Kind, std::vector<string>> names; // (the kinds are in the order to show)
    Capped unknown("subckt");
    std::vector<string> subckts;
    for (const SignalEnd& end : ends) {
        names[end.kind].push_back(place_of(q, end));
        if (end.kind != SignalEnd::Kind::Unknown ||
            q.flat().table(end.pin.place).kinds[end.pin.line].line != RecordKind::SubcktCall) {
            continue;
        }
        const string subckt = q.model_of(end.pin);
        if (std::find(subckts.begin(), subckts.end(), subckt) != subckts.end()) continue;
        subckts.push_back(subckt);
        unknown.add(why_unknown(q.signals().circuit(), subckt));
    }
    for (const auto& [kind, all] : names) {
        SignalEnds made;
        made.end = end_name(kind);
        made.count = all.size();
        made.at = name_patterns(all);
        answer.ends.push_back(std::move(made));
    }
    unknown.add_to(answer.caveats);
}

// Whether the last net of a path goes down when the first goes up
void add_sense(SignalQuestion& q, Net from, const std::vector<SignalStep>& steps,
               SignalTraceInfo& answer) {
    // (the way can start at another net of the state that `from` holds)
    int sense = q.drivers().sense_between(from, steps.front().from);
    for (const SignalStep& step : steps) {
        bool is_up = false, is_down = false, is_open = false;
        for (const Input& input : step.driver->inputs) { // (the net can be on several pins)
            if (input.net != step.from) continue;
            is_up = is_up || input.sense > 0;
            is_down = is_down || input.sense < 0;
            is_open = is_open || input.sense == 0;
        }
        sense *= is_open || is_up == is_down ? 0 : is_up ? 1 : -1;
    }
    answer.has_sense = sense != 0;
    answer.inverts = sense < 0;
}

// A trace forward from a net of a register starts at each of its nets.
void add_start(SignalQuestion& q, Net net, std::vector<string>& caveats) {
    std::vector<string> others;
    for (const Net same : q.drivers().decide(net).loop) {
        if (same != net) others.push_back(ticked(q.name_of(same)));
    }
    if (others.empty()) return;
    caveats.push_back(ticked(q.name_of(net)) + " holds one state with " + capped_list(others, 5) +
                      ": the trace starts at each of them");
}

// Opens the instance that the net is in: what is asked about it is inside.
void open_home(SignalQuestion& q, Net net) { q.drivers().ties().open(q.flat().home(net)); }

// What is not in the answer of a trace that was too large
string cut_note(const SignalTraceInfo& answer) {
    if (answer.direction != "path") {
        return "the trace is not whole: it stopped after " + std::to_string(answer.all_steps) +
               " steps. Ask with a smaller `depth`";
    }
    return answer.is_found ? "the search did not look at all ways: there can be a shorter one"
                           : "the search stopped before its end: too much is on the nets between "
                             "the two. Ask for a part of the way";
}

bool trace_path(SignalQuestion& q, Net net, Net to, signal::SignalOptions options, const Page& page,
                SignalTraceInfo& answer, QueryError& error) {
    signal::SignalTrace found;
    if (to == net) return bad_argument(error, "the two names are of one net");
    answer.is_found = find_way(q.drivers(), net, to, options, found);
    if (!answer.is_found && !found.is_cut) {
        answer.is_found = find_way(q.drivers(), to, net, options, found);
        if (answer.is_found) std::swap(net, to);
    }
    answer.direction = "path";
    answer.net = q.name_of(net);
    answer.to = q.name_of(to);
    answer.truncated = found.is_cut;
    Rows rows(q, false);
    for (const SignalStep& step : found.steps) rows.add(step);
    if (answer.is_found) {
        add_sense(q, net, found.steps, answer);
        const Net start = found.steps.front().from;
        if (start != net) {
            answer.caveats.push_back(ticked(q.name_of(net)) + " holds one state with " +
                                     ticked(q.name_of(start)) + ": the way starts there");
        }
    }
    return rows.page(page, answer, error);
}

bool trace_signal(Signals& signals, string_view scope_path, string_view name,
                  const SignalTraceOptions& asked, const Page& page, SignalTraceInfo& answer,
                  QueryError& error) {
    SignalQuestion q(signals);
    Place scope = 0;
    Net net = 0, to = 0;
    std::vector<string> notes;
    const auto find_net = [&](string_view name, Net& net) {
        return asked.are_full_names ? q.find_net("", 0, name, net, notes, error)
                                    : q.find_net(scope_path, scope, name, net, notes, error);
    };
    if (!q.find_instance(scope_path, scope, error) || !find_net(name, net)) return false;
    answer = SignalTraceInfo{};
    signal::SignalOptions options;
    options.is_forward = asked.direction == SignalDir::Forward;
    options.through_registers = asked.through_registers;
    options.depth = asked.has_depth ? asked.depth : kDepth;
    q.drivers().ties().open(scope);
    open_home(q, net);
    if (!trim(asked.to).empty()) {
        if (!find_net(asked.to, to)) return false;
        open_home(q, to);
        if (!asked.has_depth) options.depth = std::numeric_limits<std::uint32_t>::max();
        options.most_steps = kMostPathNets;
        if (!trace_path(q, net, to, options, page, answer, error)) return false;
    } else {
        const bool is_ground = q.flat().node(net) == kGround;
        answer.net = q.name_of(net);
        answer.direction = options.is_forward ? "forward" : "back";
        if (is_ground || (options.is_forward && q.flat().supply(net) != 0)) {
            return bad_argument(error, ticked(answer.net) +
                                           (is_ground ? " is the ground" : " is a supply") +
                                           ": it goes to every gate that it feeds (`net_summary` "
                                           "says what is on it)");
        }
        const signal::SignalTrace trace = signal::trace_signal(q.drivers(), net, options);
        answer.truncated = trace.is_cut;
        Rows rows(q, !options.is_forward);
        for (const SignalStep& step : trace.steps) rows.add(step);
        if (!rows.page(page, answer, error)) return false;
        add_ends(q, trace.ends, answer);
        if (options.is_forward) add_start(q, net, answer.caveats);
        for (const Net supply : trace.supplies) answer.supplies.push_back(q.name_of(supply));
        answer.supplies = name_patterns(answer.supplies);
    }
    append(notes, answer.caveats);
    answer.caveats = std::move(notes);
    if (answer.truncated) answer.caveats.push_back(cut_note(answer));
    append(answer.caveats, signals.caveats());
    return true;
}

} // namespace

bool trace_signal(const Session& session, string_view scope_path, string_view net,
                  const SignalTraceOptions& options, const Page& page, SignalTraceInfo& answer,
                  QueryError& error) {
    return session.with_signals([&](Signals& signals) {
        return trace_signal(signals, scope_path, net, options, page, answer, error);
    });
}

} // namespace spice::query
