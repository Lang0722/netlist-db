// circuit-engine [[--text PATH TEXT]... NETLIST [FILE...]] < QUESTIONS
// circuit-engine --others < QUESTIONS
// circuit-engine --tools
//
// The files have cells or models that the netlist uses and does not hold (LoadOptions::more).
// `--text`: the file PATH is read as if it had the text of the file TEXT. `--others`: answers only
// `tool`, about the netlists that the calls name themselves. `--tools`: prints the tools that an
// agent can call (src/agent/tools.h), and what it is told about them.
//
// Answers the circuit view: one question a line, its fields between tabs, and one JSON answer a
// line (navigator.h says what each one tells). Here a `|` stands for a tab, and `...` for more of
// the same:
//
// - `read|NETLIST|FILE|...||PATH|TEXT|...`: reads this netlist in place of the one before, as the
//   program does it with its arguments. Nothing is known of the one before then, but what it has
//   read and nobody has written since is not read again. The answer is `{"own", "included"}`: how
//   many letters the netlist itself has, and how many the files with it. One that cannot be read:
//   an error, and so is each answer until the next `read`
// - `changed|FILE`: would a read find something else now than this program has read? FILE: the
//   netlist that `compare` was asked for counts, too. The answer is `{"changed": true}` or `false`
// - `children|PATH`: a level of the hierarchy; no path: the top level
// - `element|PATH|NAME`: one element of a level: `children` leaves most of them out of a very large
//   one
// - `around|PATH|MOST|NAME|...||NET|...`: some elements and nets of a level: what the elements
//   share, what leads out of them, and what else is on these nets
// - `net|PATH|NET|MOST`: what is on a net of a level, through all levels
// - `find|TEXT|MOST|LEVEL`: LEVEL here and below: the path of the open level
// - `uses|DEFINITION|MOST`: where a cell is used; its number is in `children`
// - `cell|NAME|FILE|LINE|LEVEL|ELEMENT`: where to see a cell of the text. No name: the element of
//   this line. ELEMENT: its name, if the text has changes that are not saved
// - `devices|PATH|MOST|FROM`: the devices in a level and below it, with their values, behind the
//   first FROM
// - `content|PATH`: how many devices of each model that are
// - `simulation`
// - `checks|PATH|ALL`: those in a level and below it; no path: all of the netlist. ALL: any text,
//   for all rows; without it the first 1,000 of each level
// - `cells`
// - `ports`: those of each cell
// - `files`
// - `tool|NAME|ARGUMENTS|FOLDER|LEVEL`: the answer of a tool, `{"text", "isError"}`. ARGUMENTS: as
//   JSON. FOLDER: where the agent works
// - `selected|FIRST|FOLDER|PATH|ELEMENT|...||NET|...`: what the person has selected in a level, as
//   a tool tells it, from the element FIRST on. Without FIRST: in short, for a message
// - `told|WITH|FOLDER|CELL|FIRST|PATH|TEXT|...`: what is different from an earlier version, as a
//   tool tells it: the one of `compare` or `before`, or the one whose files had these texts. WITH:
//   what it is called. CELL: only what is different in this one, from the difference FIRST on
// - `news|FOLDER|CHECKS`: what is new in the checks since this earlier answer to `checks` with all
//   rows, and what is gone, as a tool tells it
// - `place|NAME|HOW|PATH|...`: what a name means in one of these levels, or elsewhere
//   (name_reader.h). Nothing has it: an error that tells names which are like it. HOW: `name`: then
//   `{}`; `word`: the same, and it counts only if an element there or a cell is called so, as any
//   word of a text can be the name of a net
// - `write|FILE|PATH|...`: writes the cells of these levels, with all that they need, as a netlist
//   of its own (cell_file.h)
// - `results|FILE`: the operating points in a listing of HSPICE (results.h); without a file: none
//   any more
// - `point|NUMBER`: opens another one of them
// - `compare|FILE`: what is different from an earlier version of the netlist (changes.h); without a
//   file: none any more
// - `before|PATH|TEXT|...`: the same, when files of the netlist had these texts in that version
// - `was|QUESTION`: the answer of that earlier version
// - `propose|PATH|TEXT|...`: what would be different with these texts in place of files of the
//   netlist, as many as there are; without one: nothing is proposed any more
// - `would|QUESTION`: the answer of the netlist with these texts
// - `since|PATH|TEXT|...`: what has changed since files of the netlist had these texts; none of it
//   is kept
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "agent/bench.h"
#include "agent/difference.h"
#include "agent/netlists.h"
#include "agent/part.h"
#include "agent/tools.h"
#include "view/cell_file.h"
#include "view/changes.h"
#include "view/name_reader.h"
#include "view/navigator.h"

namespace agent = spice::agent;
namespace view = spice::view;
using spice::query::JsonWriter;

namespace {

std::vector<std::string> fields_of(const std::string& line) {
    std::vector<std::string> fields;
    for (std::size_t start = 0; start <= line.size();) {
        const std::size_t end = std::min(line.find('\t', start), line.size());
        fields.push_back(line.substr(start, end - start));
        start = end + 1;
    }
    // (so each question has the fields that it reads. Behind those of `place` come paths, and an
    // empty one would be the top level)
    fields.resize(std::max<std::size_t>(fields.size(), fields[0] == "place" ? 4 : 6));
    return fields;
}

// Texts that are read in place of files
using Texts = std::vector<spice::StandIn>;

// The pairs PATH TEXT behind a question, from the field `first` on
Texts texts_of(const std::vector<std::string>& field, std::size_t first = 1) {
    Texts texts;
    for (std::size_t k = first; k + 1 < field.size(); k += 2)
        if (!field[k].empty()) texts.push_back({field[k], field[k + 1]});
    return texts;
}

// What `read` asks for
spice::query::LoadOptions options_of(const std::vector<std::string>& field) {
    const auto middle = std::find(field.begin() + 2, field.end(), std::string());
    spice::query::LoadOptions options;
    options.path = field[1];
    options.more.assign(field.begin() + 2, middle);
    options.stand_ins = texts_of(field, static_cast<std::size_t>(middle - field.begin()) + 1);
    return options;
}

// Those behind the first field of a question. An empty one is the top level, but fields that nobody
// wrote are empty, too
std::vector<std::string> paths_of(const std::vector<std::string>& field) {
    std::vector<std::string> paths(field.begin() + 2, field.end());
    while (paths.size() > 1 && paths.back().empty()) paths.pop_back();
    return paths;
}

using Version = std::unique_ptr<agent::Netlist>; // null: there is none
constexpr const char* kNone = "no netlist is open";

// ---- for an agent

// The tools with their arguments: `files` and `writes` are those that name a file to read or to
// write
void print_tools() {
    JsonWriter out;
    const auto names_of = [&](const char* key, const agent::Tool& tool,
                              agent::Argument::File file) {
        out.key(key);
        out.begin_array();
        for (const agent::Argument& one : tool.arguments)
            if (one.file == file) out.string(one.name);
        out.end_array();
    };
    out.begin_object();
    out.string("about", agent::about_the_tools());
    out.key("tools");
    out.begin_array();
    for (const agent::Tool& tool : agent::tools()) {
        out.begin_object();
        out.string("name", tool.name);
        out.string("description", tool.about);
        out.key("schema");
        agent::write_schema(out, tool.arguments);
        out.boolean("readOnly", !tool.writes());
        names_of("files", tool, agent::Argument::File::Read);
        names_of("writes", tool, agent::Argument::File::Written);
        out.end_object();
    }
    out.end_array();
    out.end_object();
    std::cout << out.take() << "\n";
}

std::string as_json(const agent::Answer& answer) {
    JsonWriter out;
    out.begin_object();
    out.string("text", answer.text);
    if (answer.is_error) out.boolean("isError", true);
    out.end_object();
    return out.take();
}

// `call(tool, arguments)`: asks it about a netlist
template <class Call>
std::string call_tool(const std::vector<std::string>& field, const Call& call) {
    const agent::Tool* tool = agent::tool_named(field[1]);
    agent::Value arguments;
    if (tool == nullptr) return as_json({"There is no tool " + field[1] + ".", true});
    if (!spice::query::parse_json(field[2], arguments))
        return as_json({"The arguments are no JSON.", true});
    return as_json(call(*tool, arguments));
}
std::string call_tool(agent::Netlist& of, const std::vector<std::string>& field) {
    return call_tool(field, [&](const agent::Tool& tool, const agent::Value& arguments) {
        agent::Bench bench(of, field[3], field[4]);
        return agent::call(tool, bench, arguments);
    });
}
void answer_others() {
    agent::Netlists netlists;
    for (std::string line; std::getline(std::cin, line);) {
        const std::vector<std::string> field = fields_of(line);
        std::cout << (field[0] != "tool"
                          ? view::error_text(kNone)
                          : call_tool(field,
                                      [&](const agent::Tool& tool, const agent::Value& arguments) {
                                          return netlists.call(
                                              tool, agent::netlist_of(arguments, field[3]),
                                              field[3], arguments);
                                      }))
                  << "\n"
                  << std::flush;
    }
}

std::string selected(agent::Netlist& of, const std::vector<std::string>& field) {
    agent::Bench bench(of, field[2], field[3]);
    agent::Selection selection;
    const auto middle = std::find(field.begin() + 4, field.end(), std::string());
    selection.elements.assign(field.begin() + 4, middle);
    for (auto net = middle; net != field.end(); ++net)
        if (!net->empty()) selection.nets.push_back(*net);
    agent::Answer told;
    told.is_error =
        field[1].empty()
            ? !agent::selected_text(bench, field[3], selection, told.text)
            : !agent::part_text(bench, field[3], selection,
                                std::strtoull(field[1].c_str(), nullptr, 10), true, told.text);
    told.text = agent::cut(told.text);
    return as_json(told);
}

// `was`: with the texts that it was read with in place of files
std::string told(agent::Netlist& of, const agent::Netlist& was, const Texts& texts,
                 const std::vector<std::string>& field) {
    agent::Bench bench(of, field[2], "");
    agent::Answer told;
    const agent::Part part = {
        field[3], std::max<std::size_t>(1, std::strtoull(field[4].c_str(), nullptr, 10))};
    told.is_error = !agent::difference_text(bench, {was, field[1], texts}, part, told.text);
    told.text = agent::cut(told.text);
    return as_json(told);
}

std::string news(agent::Netlist& of, const std::vector<std::string>& field) {
    const agent::Bench bench(of, field[1], "");
    agent::Value was, now;
    agent::Answer told;
    told.is_error = !agent::read_answer(field[2], was, told.text) ||
                    !agent::read_answer(of.navigator().checks("", true), now, told.text);
    if (!told.is_error) told.text = agent::news_of_checks(was, now, bench);
    return as_json(told);
}

// `{"at": "X1", "part": "M3"}`, or with `net`, or the level alone; `level`: the one that the name
// leads to
std::string place(view::Navigator& of, const std::vector<std::string>& field) {
    view::NameReader reader(of);
    view::Named found;
    const std::vector<std::string> here(field.begin() + 3, field.end());
    std::string fault;
    if ((field[2] == "word" && !reader.is_element_or_cell(field[1], here)) ||
        !reader.read(field[1], here, found)) {
        if (!field[2].empty()) return "{}";
        reader.find(field[1], field[3], found, fault);
        return view::error_text(fault);
    }
    JsonWriter out;
    out.begin_object();
    out.string("at", found.at);
    if (found.what == view::Named::What::Element) out.string("part", found.name);
    if (found.what == view::Named::What::Net) out.string("net", found.name);
    if (!found.cell.empty()) out.string("cell", found.cell);
    out.string("level", found.level());
    out.end_object();
    return out.take();
}

std::string answer(agent::Netlist& netlist, const std::vector<std::string>& field) {
    view::Navigator& of = netlist.navigator();
    const auto number = [&](std::size_t k) {
        return static_cast<std::size_t>(std::strtoull(field[k].c_str(), nullptr, 10));
    };
    const std::string& question = field[0];
    return question == "children"  ? of.children(field[1])
           : question == "element" ? of.element(field[1], field[2])
           : question == "around" ? of.around(field[1], number(2), {field.begin() + 3, field.end()})
           : question == "net"    ? of.net(field[1], field[2], number(3))
           : question == "find"   ? of.find(field[1], number(2), field[3])
           : question == "uses"   ? of.uses(number(1), number(2))
           : question == "cell" ? of.cell(field[1], field[2], static_cast<std::uint32_t>(number(3)),
                                          field[4], field[5])
           : question == "devices"    ? of.devices(field[1], number(2), number(3))
           : question == "content"    ? of.content(field[1])
           : question == "simulation" ? of.simulation()
           : question == "checks"     ? of.checks(field[1], !field[2].empty())
           : question == "cells"      ? of.cells()
           : question == "ports"      ? of.ports()
           : question == "files"      ? of.files()
           : question == "tool"       ? call_tool(netlist, field)
           : question == "selected"   ? selected(netlist, field)
           : question == "news"       ? news(netlist, field)
           : question == "place"      ? place(of, field)
           : question == "write"      ? view::write_cell(of, paths_of(field), field[1])
           : question == "results"    ? of.results(field[1])
           : question == "point"      ? of.point(number(1))
                                      : view::error_text("no such question");
}

// The netlist that is open, and those that are compared with it
class Desk {
  public:
    // False: `fault()` says why it cannot be read
    bool read(spice::query::LoadOptions options);
    const std::string& fault() const { return fault_; }
    std::string reply(std::vector<std::string> field); // to a question

  private:
    std::string sizes() const;
    std::string changed(const std::string& other) const;
    std::string compare(const std::vector<std::string>& field);
    std::string propose(const Texts& texts);
    std::string since(const Texts& texts);
    std::string tell(const std::vector<std::string>& field);

    // What the last netlist was made of (LoadOptions::before)
    std::shared_ptr<const spice::query::Parsed> parsed_;
    Version now_, was_, would_; // the open one, the one it is compared with, the one proposed
    Texts was_texts_;
    std::string fault_ = kNone;
};

bool Desk::read(spice::query::LoadOptions options) {
    now_.reset();
    was_.reset();
    would_.reset();
    was_texts_.clear();
    options.before = parsed_;
    now_ = agent::Netlist::load(std::move(options), fault_);
    if (now_ != nullptr) parsed_ = now_->parsed();
    return now_ != nullptr;
}

std::string Desk::reply(std::vector<std::string> field) {
    const std::string question = field[0];
    if (question == "read") return read(options_of(field)) ? sizes() : view::error_text(fault_);
    if (now_ == nullptr) return view::error_text(fault_);
    if (question == "changed") return changed(field[1]);
    if (question == "compare" || question == "before") return compare(field);
    if (question == "propose") return propose(texts_of(field));
    if (question == "since") return since(texts_of(field));
    if (question == "told") return tell(field);
    if (question != "was" && question != "would") return answer(*now_, field);
    const Version& one = question == "was" ? was_ : would_;
    if (one == nullptr)
        return view::error_text(question == "was" ? "no other version is open"
                                                  : "nothing is proposed");
    field.erase(field.begin());
    field.emplace_back();
    return answer(*one, field);
}

std::string Desk::sizes() const {
    const spice::Deck& deck = now_->parsed()->deck;
    const std::size_t own = deck.files[deck.top_files.front()]->text.size();
    std::size_t all = 0;
    for (const auto& file : deck.files) all += file->text.size();
    JsonWriter out;
    out.begin_object();
    out.number("own", own);
    out.number("included", all - own);
    out.end_object();
    return out.take();
}

std::string Desk::changed(const std::string& other) const {
    const auto is_same = [](const Version& one) { return one->changed() == spice::Changed::No; };
    const bool has_other =
        other.empty() || (was_ != nullptr && was_->file() == other && is_same(was_));
    JsonWriter out;
    out.begin_object();
    out.boolean("changed", !has_other || !is_same(now_));
    out.end_object();
    return out.take();
}

std::string Desk::compare(const std::vector<std::string>& field) {
    was_.reset();
    was_texts_ = field[0] == "before" ? texts_of(field) : Texts();
    if (field[1].empty()) return "{}";
    was_ =
        field[0] == "before" ? now_->with_texts(was_texts_, fault_) : now_->other(field[1], fault_);
    return was_ == nullptr ? view::error_text(fault_)
                           : view::changes(was_->navigator(), now_->navigator(), was_texts_);
}

std::string Desk::propose(const Texts& texts) {
    would_.reset();
    if (texts.empty()) return "{}";
    would_ = now_->with_texts(texts, fault_);
    return would_ == nullptr ? view::error_text(fault_)
                             : view::changes(now_->navigator(), would_->navigator(), texts);
}

std::string Desk::since(const Texts& texts) {
    const Version earlier = now_->with_texts(texts, fault_);
    return earlier == nullptr ? view::error_text(fault_)
                              : view::changes(earlier->navigator(), now_->navigator(), texts);
}

std::string Desk::tell(const std::vector<std::string>& field) {
    const Texts texts = texts_of(field, 5);
    if (texts.empty())
        return was_ == nullptr ? as_json({"No other version is open.", true})
                               : told(*now_, *was_, was_texts_, field);
    const Version earlier = now_->with_texts(texts, fault_);
    return earlier == nullptr ? as_json({fault_, true}) : told(*now_, *earlier, texts, field);
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::string> files{argv + 1, argv + argc};
    if (files.size() == 1 && files[0] == "--tools") return print_tools(), 0;
    if (files.size() == 1 && files[0] == "--others") return answer_others(), 0;
    Desk desk;
    if (!files.empty()) {
        spice::query::LoadOptions options;
        for (; files.size() > 3 && files[0] == "--text";
             files.erase(files.begin(), files.begin() + 3))
            options.stand_ins.push_back({files[1], files[2]});
        options.path = files.front();
        options.more.assign(files.begin() + 1, files.end());
        if (!desk.read(std::move(options))) return std::cerr << desk.fault() << "\n", 1;
    }
    for (std::string line; std::getline(std::cin, line);)
        std::cout << desk.reply(fields_of(line)) << "\n" << std::flush;
    return 0;
}
