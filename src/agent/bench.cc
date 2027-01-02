#include "agent/bench.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <utility>

#include "agent/words.h"
#include "deck/same_deck.h"
#include "text/chars.h"

namespace spice::agent {

namespace fs = std::filesystem;
using std::string;
using std::string_view;
using view::Named;

// -------------------------------------------------------------------- the netlist

std::unique_ptr<Netlist> Netlist::load(query::LoadOptions options, string& fault) {
    options.as_written = true;
    query::LoadError error;
    std::shared_ptr<const query::Parsed> parsed = query::Session::parse(options, error);
    if (parsed == nullptr) return fault = error.message, nullptr;
    std::unique_ptr<Netlist> netlist(new Netlist);
    if (!netlist->take(std::move(parsed), options, fault)) netlist.reset();
    return netlist;
}

query::LoadOptions Netlist::again() const {
    query::LoadOptions options = session_->options();
    options.before = parsed_;
    return options;
}

std::unique_ptr<Netlist> Netlist::other(const string& file, string& fault) const {
    query::LoadOptions options = again();
    options.path = file;
    return load(std::move(options), fault);
}

std::unique_ptr<Netlist> Netlist::with_texts(std::vector<StandIn> texts, string& fault) const {
    query::LoadOptions options = again();
    options.stand_ins = std::move(texts);
    return load(std::move(options), fault);
}

bool Netlist::read_again(Changed& files, string& fault) {
    const query::LoadOptions options = again();
    query::LoadError error;
    std::shared_ptr<const query::Parsed> parsed = query::Session::parse(options, error);
    if (parsed == nullptr) return fault = error.message, false;
    files = std::max(spice::changed(parsed_->deck, parsed->deck), changed_wires());
    if (files != Changed::No) return take(std::move(parsed), options, fault);
    parsed_ = std::move(parsed);
    return true;
}

Changed Netlist::changed() const {
    return std::max(query::Session::changed(again()), changed_wires());
}

Changed Netlist::changed_wires() const {
    return session_->with_dspf([](const auto& dspf) { return dspf.changed(); });
}

bool Netlist::take(std::shared_ptr<const query::Parsed> parsed, const query::LoadOptions& options,
                   string& fault) {
    query::LoadError error;
    std::unique_ptr<query::Session> session = query::Session::of_parse(parsed, options, error);
    if (session == nullptr) return fault = error.message, false;
    parsed_ = std::move(parsed);
    navigator_.reset(); // (it is about the session of before)
    session_ = std::move(session);
    navigator_ = std::make_unique<view::Navigator>(*session_);
    return true;
}

// -------------------------------------------------------------------------- files

string whole_path(const string& folder, string_view file) {
    const char* home = file.substr(0, 2) == "~/" ? std::getenv("HOME") : nullptr;
    const fs::path path =
        home != nullptr ? fs::path(home) / file.substr(2) : fs::path(folder) / file;
    return path.lexically_normal().string();
}

string Bench::file_name(const string& file) const {
    if (folder_.empty()) return file;
    const fs::path way = fs::path(file).lexically_relative(folder_);
    return way.empty() || way == "." || *way.begin() == ".." ? file : way.string();
}

string Bench::place(const string& path, std::uint64_t line) const {
    return file_name(path.empty() ? file() : path) + ":" + std::to_string(line);
}

string Bench::place_of(const Value& one) const {
    return place(text_of(one["file"]), number_of(one["line"]));
}

// -------------------------------------------------------------------------- names

bool Bench::find(const string& name, const string& near, Named& found, string& fault) {
    return view::NameReader(navigator()).find(name, near, found, fault);
}

bool Bench::find_net(const string& name, const string& near, Named& found, string& fault) {
    if (!view::NameReader(navigator(), true).find(name, near, found, fault)) return false;
    if (found.what == Named::What::Net) return true;
    fault = name + " is " +
            (found.what == Named::What::Element ? "an element" : "a cell or a level") +
            ", not a net.";
    return false;
}

bool Bench::find_level(const string* name, string& path, string& fault) {
    path = level_;
    if (name == nullptr) return true;
    view::NameReader reader(navigator());
    const string asked(trim(*name));
    if (reader.read_path(asked, path)) return true;
    path.clear();
    // (something else can have this name: a cell can be called `top`, too)
    const bool is_top = asked.empty() || is_one_of(asked, {"top", "the top level"});
    Named found;
    if (is_top ? !reader.read(asked, {level_}, found) : !reader.find(asked, level_, found, fault)) {
        return is_top;
    }
    if (found.what == Named::What::Level || found.has_level) {
        path = found.level();
        return true;
    }
    if (is_top) return true;
    if (found.what == Named::What::Net) {
        fault = asked + " is a net. circuit_net tells what is on it.";
    } else if (view::is_block(found.kind)) {
        fault = asked + " is an instance of " + found.model +
                ", and the netlist does not have this cell.";
    } else {
        fault = asked + " is a device: there is nothing in it.";
    }
    return false;
}

// ------------------------------------------------------------------------ answers

bool read_answer(const string& json, Value& answer, string& fault) {
    if (!query::parse_json(json, answer)) {
        fault = "The answer cannot be read.";
        return false;
    }
    if (const string* error = answer["error"].string()) {
        fault = sentence(*error) + (error->empty() || error->back() == '.' ? "" : ".");
        return false;
    }
    return true;
}

string text_of(const Value& value) { return value.string() == nullptr ? "" : *value.string(); }
std::uint64_t number_of(const Value& value) { return value.natural().value_or(0); }
double real_of(const Value& value) { return value.number().value_or(NAN); }
bool is_yes(const Value& value) { return value.boolean().value_or(false); }

string path_of(const string& level, string_view name) {
    return level.empty() ? string(name) : level + "." + string(name);
}

string level_name(const string& path) { return path.empty() ? "the top level" : path; }

} // namespace spice::agent
