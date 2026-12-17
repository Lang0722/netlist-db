// The answer `element_info`.
#include "query/element_info.h"

#include <algorithm>
#include <memory>

#include "dspf/files.h"
#include "dspf/format/syntax.h"
#include "dspf/level_nets.h"
#include "query/element.h"
#include "query/other_runs.h"
#include "query/paths.h"
#include "query/show.h"
#include "query/subckts.h"
#include "query/values.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

const char* const kConnectRule =
    "HSPICE keeps the first node of the first `.connect` statement of the net, measured: decks "
    "of `scripts/hspice_kit/connect`";

void add(std::vector<string>& caveats, std::vector<string> more) {
    for (string& caveat : more) caveats.push_back(std::move(caveat));
}

// The values as written: a V or I line has `dc`, its function with the text
// of its arguments, then the others
std::vector<NameText> written_params(const PathElement& element) {
    const ElementLine& line = *element.line;
    const ElementValues& values = element.values;
    std::vector<NameText> params;
    auto add_value = [&](const ElementValue& value) {
        params.push_back({string(value.name), written(*line.file, value.text)});
    };
    if (values.unread_value.is_set()) {
        const char* name = line.kind() == RecordKind::Resistor ? "r" : "c";
        params.push_back({name, written(*line.file, values.unread_value)});
    }
    for (const ElementValue& value : values.values) {
        if (value.form == ElementValue::Form::Place && value.name == "dc") add_value(value);
    }
    if (values.function.is_set()) {
        params.push_back(
            {string(line.text(values.function)), written(*line.file, values.function_text)});
    }
    for (const ElementValue& value : values.values) {
        const bool dc = value.form == ElementValue::Form::Place && value.name == "dc";
        if (!dc && value.form != ElementValue::Form::Argument) add_value(value);
    }
    return params;
}

// The pins, with the nodes that the `.connect` statements of the level join
// them to, and the caveats of these joins
void pins_and_joins(const Session& session, const FoundPath& found, const PathElement& element,
                    ElementInfo& answer) {
    const PathLevel& level = found.levels[element.level];
    // The nets of the level only when it has `.connect` statements: they
    // read every line of the level
    const bool connects =
        !in_order(*level.level, *level.branches, &Level::connects, &BlockPlace::connects).empty();
    std::unique_ptr<dspf::LevelNets> nets;
    if (connects) nets.reset(new dspf::LevelNets(element.holder, *level.level, *level.branches));
    const ConnectJoins no_joins;
    const ConnectJoins& joins = nets != nullptr ? nets->joins() : no_joins;
    std::vector<string> moved;
    std::vector<string> keys; // of the nets of the pins
    for (std::size_t k = 0; k < element.nodes.size(); ++k) {
        PinNet pin;
        pin.role = element.roles[k];
        pin.net = string(element.nodes[k]);
        const string_view joined = joins.node_of(element.nodes[k]);
        if (node_key(joined) != node_key(element.nodes[k])) {
            pin.joined_net = string(joined);
            moved.push_back(pin.role + " on " + ticked(pin.net) + " is on " +
                            ticked(pin.joined_net));
        }
        keys.push_back(node_key(element.nodes[k]));
        keys.push_back(node_key(joined));
        answer.pins.push_back(std::move(pin));
    }
    if (!moved.empty()) {
        string list;
        for (const string& one : moved) list += (list.empty() ? "" : ", ") + one;
        answer.caveats.push_back("`.connect` joins nodes of " + ticked(element.line->name()) +
                                 " to other nodes, so HSPICE evaluates them as the nodes it "
                                 "keeps: " +
                                 list + " (" + kConnectRule +
                                 "). `net` is the node as written; `joined_net` is the node that "
                                 "HSPICE keeps, and `net_info` gives one net for either name");
    }
    if (element.holder != nullptr) return;
    const std::vector<Level>& alters = session.netlist().alters;
    for (std::size_t k = 0; k < alters.size(); ++k) {
        for (const Item<Connect>& c : alters[k].connects) {
            const string_view node1 = c.text(c->node1);
            const string_view node2 = c.text(c->node2);
            auto on_pin = [&](string_view node) {
                return std::find(keys.begin(), keys.end(), node_key(node)) != keys.end();
            };
            if (!on_pin(node1) && !on_pin(node2)) continue;
            answer.caveats.push_back("`.connect " + string(node1) + " " + string(node2) +
                                     "` of .alter #" + std::to_string(k + 1) + " at " +
                                     loc_text(session, c.file, c->node1.line) +
                                     " joins these nodes in the later runs: this answer describes "
                                     "the first run");
        }
    }
}

// The value of a parasitic line as written: the word after `r=` (`c=`),
// else the first that is no `name=value`
string parasitic_value(const dspf::RcWords& words, char letter) {
    string_view rest = words.rest;
    string_view first;
    while (!rest.empty()) {
        rest = trim_start(rest);
        const std::size_t end = std::min(rest.find_first_of(" \t\r\n"), rest.size());
        const string_view word = rest.substr(0, end);
        rest = rest.substr(end);
        const std::size_t eq = word.find('=');
        if (eq == string_view::npos) {
            if (first.empty()) first = word;
        } else if (eq == 1 && ascii_lower(word[0]) == letter) {
            return string(word.substr(2));
        }
    }
    return string(first);
}

bool parasitic_info(Readers& readers, const Session& session, const FoundPath& found,
                    string_view asked, ElementInfo& answer, QueryError& error) {
    const dspf::IncludedDspf& dspf = *found.flat.dspf;
    dspf::ReadError failed;
    const dspf::ParasiticLines* lines = readers.dspf.parasitics(dspf.file(), failed);
    if (lines == nullptr) {
        const QueryError::Kind kind = failed.changed ? QueryError::Kind::SourceChanged
                                                     : QueryError::Kind::SourceUnreadable;
        return query_failed(error, kind,
                            "the DSPF " + ticked(dspf.path()) + " cannot be read again (" +
                                failed.text() + "): its parasitic lines are not given");
    }
    const dspf::ParasiticLine& line = *found.parasitic;
    // the words of the statement, over its `+` lines
    const string text = one_line(lines->statement(line), false);
    dspf::RcWords words;
    dspf::read_rc_words(text, words);
    const bool resistor = line.letter == dspf::RcLetter::R;
    answer = ElementInfo{};
    answer.path = ascii_lower(trim_end(trim_start(asked)));
    answer.kind = resistor ? "resistor" : "capacitor";
    answer.def = def_name(found.steps.back().def);
    for (std::size_t k = 0; k < 2; ++k) {
        answer.pins.push_back({k == 0 ? "1" : "2", string(words.nodes[k]), string()});
    }
    answer.params.push_back({resistor ? "r" : "c", parasitic_value(words, resistor ? 'r' : 'c')});
    answer.loc = Loc{dspf.path(), line.line};
    answer.caveats = line_caveats(found, readers);
    add(answer.caveats, path_alter_caveats(session, found));
    return true;
}

} // namespace

bool element_info(const Session& session, string_view path, ElementInfo& answer,
                  QueryError& error) {
    return session.with_readers([&](Readers& readers) {
        FoundPath found;
        if (!find_path(session, readers, path, PathWant::Element, found, error)) {
            return false;
        }
        if (found.parasitic != nullptr) {
            return parasitic_info(readers, session, found, path, answer, error);
        }
        if (found.element == nullptr) {
            return bad_argument(error, "the path is empty: it names the root, not an element");
        }
        PathElement element;
        read_element(readers, found, element);
        const ElementLine& line = *element.line;
        answer = ElementInfo{};
        answer.path = found.path;
        answer.kind = kind_name(line.kind(), line.name());
        answer.def = def_name(element.holder);
        if (line.kind() == RecordKind::SubcktCall) {
            answer.callee = string(line.text(line.subckt_call().subckt));
            if (found.binds_to != nullptr) answer.binds_to = def_name(found.binds_to);
        } else {
            answer.model = string(element.values.model);
        }
        answer.params = written_params(element);
        string from_card = value_of_card(readers, session, element);
        if (!from_card.empty()) {
            const char* letter = line.kind() == RecordKind::Resistor    ? "r"
                                 : line.kind() == RecordKind::Capacitor ? "c"
                                                                        : "l";
            answer.params.insert(answer.params.begin(), {letter, answer.model});
        }
        answer.loc = session.loc(line.file, line.name_span().line);
        answer.caveats = reading_caveats(found, path);
        const string unread = unread_value(element);
        if (!unread.empty()) answer.caveats.push_back(unread);
        if (!from_card.empty()) answer.caveats.push_back(std::move(from_card));
        add(answer.caveats, element_problems(found, true));
        add(answer.caveats, line_caveats(found, readers));
        add(answer.caveats, path_alter_caveats(session, found));
        pins_and_joins(session, found, element, answer);
        return true;
    });
}

} // namespace spice::query
