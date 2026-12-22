// The helpers of the tests of the queries: decks loaded for a test, the
// answers of the queries (a query that is to succeed and fails, fails the
// test), the golden corpus, diagnostics and number comparisons.
#pragma once

#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "query/diagnostics.h"
#include "query/element_info.h"
#include "query/instances_of.h"
#include "query/json.h"
#include "query/net_info.h"
#include "query/resolve_element.h"
#include "query/resolve_model.h"
#include "query/resolve_param.h"
#include "query/session.h"
#include "query/subckts.h"
#include "query/summary.h"
#include "query/trace_net.h"
#include "json_value.h"
#include "temp_folder.h"

namespace query_kit {

using namespace spice::query;

// ------------------------------------------------------------ the repository

// The path of `rel` in the repository
inline std::string repo(const std::string& rel) { return std::string(SPICE_REPO_DIR) + "/" + rel; }

// The text of the file `path`
inline std::string read_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    EXPECT_TRUE(in.good()) << path;
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

// The lines of `text`, without their line ends
inline std::vector<std::string> lines_of(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
    }
    return lines;
}

// The names of the case folders of the golden corpus (`golden/cases`), sorted
inline std::vector<std::string> golden_cases() {
    std::vector<std::string> names;
    for (const auto& entry : std::filesystem::directory_iterator(repo("golden/cases"))) {
        if (entry.is_directory()) names.push_back(entry.path().filename().string());
    }
    std::sort(names.begin(), names.end());
    return names;
}

// The JSON value of `text`; a test failure when it is not JSON
inline Json json_of(const std::string& text) {
    Json value;
    EXPECT_TRUE(Json::parse(text, value)) << text.substr(0, 200);
    return value;
}

// The JSON value of the file `path`
inline Json json_file(const std::string& path) { return json_of(read_file(path)); }

// The JSON of `answer`, as the engine writes it
template <class T>
Json json(const T& answer) {
    return json_of(to_json(answer));
}

// The `expected.json` of the golden case `name`
inline Json expected(const std::string& name) {
    return json_file(repo("golden/cases/" + name + "/expected.json"));
}

// ----------------------------------------------------------------- answers

// The answer of a query, or its error
template <class T>
struct Reply {
    bool ok = false;
    T answer;
    QueryError error;

    // The answer; a test failure when the query failed
    T get() const {
        if (!ok) ADD_FAILURE() << "the query failed: " << error.message;
        return answer;
    }
    // The error; a test failure when the query answered
    QueryError err() const {
        if (ok) ADD_FAILURE() << "the query answered, an error was expected";
        return error;
    }
    // Failed with an error of kind `kind`
    bool failed_with(QueryError::Kind kind) const { return !ok && error.kind == kind; }
};

// A page of every item
inline Page all_page() {
    Page page;
    page.limit = std::numeric_limits<std::size_t>::max();
    return page;
}

// A page of `limit` items after `cursor`
inline Page page_after(std::size_t limit, const std::string& cursor) {
    Page page;
    page.limit = limit;
    page.has_cursor = true;
    page.cursor = cursor;
    return page;
}

inline Page page_of_size(std::size_t limit) {
    Page page;
    page.limit = limit;
    return page;
}

// A deck loaded for a test, and its queries. A load that failed failed the
// test, and every query of it fails.
class Net {
  public:
    Net() = default;
    explicit Net(std::unique_ptr<Session> session) : session_(std::move(session)) {}

    bool loaded() const { return session_ != nullptr; }
    const Session& session() const { return *session_; }

    Summary summary() const { return loaded() ? spice::query::summary(*session_) : Summary(); }

    // `level` null: every level
    Reply<Paged<DiagnosticRow>> diagnostics(std::optional<DiagLevel> level,
                                            const Page& page = Page()) const {
        return ask<Paged<DiagnosticRow>>([&](auto& answer, auto& error) {
            return spice::query::diagnostics(*session_, level ? &*level : nullptr, page, answer,
                                             error);
        });
    }
    Reply<Paged<SubcktRow>> list_subckts(std::string_view filter, SubcktSort sort,
                                         const Page& page) const {
        return ask<Paged<SubcktRow>>([&](auto& answer, auto& error) {
            return spice::query::list_subckts(*session_, filter, sort, page, answer, error);
        });
    }
    Reply<SubcktInfo> subckt_info(std::string_view name, const Page& page = Page()) const {
        return ask<SubcktInfo>([&](auto& answer, auto& error) {
            return spice::query::subckt_info(*session_, name, page, answer, error);
        });
    }
    Reply<SubcktText> subckt_text(std::string_view name, const Page& page = Page()) const {
        return ask<SubcktText>([&](auto& answer, auto& error) {
            return spice::query::subckt_text(*session_, name, page, answer, error);
        });
    }
    Reply<Paged<InstanceRef>> instances_of(std::string_view name, const Page& page) const {
        return ask<Paged<InstanceRef>>([&](auto& answer, auto& error) {
            return spice::query::instances_of(*session_, name, page, answer, error);
        });
    }
    Reply<ElementInfo> element_info(std::string_view path) const {
        return ask<ElementInfo>([&](auto& answer, auto& error) {
            return spice::query::element_info(*session_, path, answer, error);
        });
    }
    Reply<Resolved> resolve_param(std::string_view scope_path, std::string_view name) const {
        return ask<Resolved>([&](auto& answer, auto& error) {
            return spice::query::resolve_param(*session_, scope_path, name, answer, error);
        });
    }
    Reply<ElementParams> resolve_element(std::string_view path) const {
        return ask<ElementParams>([&](auto& answer, auto& error) {
            return spice::query::resolve_element(*session_, path, answer, error);
        });
    }
    Reply<ModelParams> resolve_model(std::string_view path, const std::vector<std::string>& names,
                                     const Page& page = Page()) const {
        return ask<ModelParams>([&](auto& answer, auto& error) {
            return spice::query::resolve_model(*session_, path, names, page, answer, error);
        });
    }
    Reply<NetInfo> net_info(std::string_view scope_path, std::string_view net, NetView view,
                            const Page& page = Page()) const {
        return ask<NetInfo>([&](auto& answer, auto& error) {
            return spice::query::net_info(*session_, scope_path, net, view, page, answer, error);
        });
    }
    Reply<NetTrace> trace_net(std::string_view scope_path, std::string_view net, TraceDir direction,
                              std::uint32_t depth, const Page& page = Page()) const {
        return ask<NetTrace>([&](auto& answer, auto& error) {
            return spice::query::trace_net(*session_, scope_path, net, direction, depth, page,
                                           answer, error);
        });
    }

  private:
    template <class T, class Ask>
    Reply<T> ask(Ask query) const {
        Reply<T> reply;
        if (!loaded()) {
            reply.error.message = "the deck is not loaded";
            return reply;
        }
        reply.ok = query(reply.answer, reply.error);
        return reply;
    }

    std::shared_ptr<Session> session_;
};

// ------------------------------------------------------------------- loads

// The options of a load of `path`
inline LoadOptions options_for(const std::string& path) {
    LoadOptions options;
    options.path = path;
    return options;
}

// The load of `options`, or its error
inline Net try_load(const LoadOptions& options, LoadError& error) {
    return Net(Session::load(options, error));
}

// The load of `options`; a test failure when it fails
inline Net load(const LoadOptions& options) {
    LoadError error;
    Net net = try_load(options, error);
    if (!net.loaded()) ADD_FAILURE() << options.path << ": " << error.message;
    return net;
}

inline Net load(const std::string& path) { return load(options_for(path)); }

// The load of `path` rooted at the definition `top`
inline Net load_top(const std::string& path, const std::string& top) {
    LoadOptions options = options_for(path);
    options.has_top = true;
    options.top = top;
    return load(options);
}

using Files = std::vector<std::pair<std::string, std::string>>;

// Writes `files` (name, text) into the folder `dir` of `folder`; the path of
// the first
inline std::string write_deck(const TempFolder& folder, const std::string& dir,
                              const Files& files) {
    for (const auto& file : files)
        folder.write(dir + "/" + file.first, file.second);
    return folder.file(dir + "/" + files.front().first);
}

// Writes `text` as `main.sp` in the folder `dir` of `folder`, and loads it
inline Net load_text(const TempFolder& folder, const std::string& dir, const std::string& text) {
    return load(write_deck(folder, dir, {{"main.sp", text}}));
}

// ------------------------------------------------------------- diagnostics

// The diagnostics of `level` (every level for none), on one page
inline std::vector<DiagnosticRow> diagnostics_of(const Net& net,
                                                 std::optional<DiagLevel> level = std::nullopt) {
    return net.diagnostics(level, all_page()).get().items;
}

inline std::vector<DiagnosticRow> all_diags(const Net& net) { return diagnostics_of(net); }

inline std::vector<DiagnosticRow> diags_of_level(const Net& net, DiagLevel level) {
    return diagnostics_of(net, level);
}

// The diagnostics of `diags` with the code `code`
inline std::vector<DiagnosticRow> of_code(const std::vector<DiagnosticRow>& diags,
                                          std::string_view code) {
    std::vector<DiagnosticRow> found;
    for (const DiagnosticRow& d : diags) {
        if (d.code == code) found.push_back(d);
    }
    return found;
}

// The diagnostics of the load with the code `code`
inline std::vector<DiagnosticRow> with_code(const Net& net, std::string_view code) {
    return of_code(all_diags(net), code);
}

// The codes of `diags`, in order
inline std::vector<std::string> codes_of(const std::vector<DiagnosticRow>& diags) {
    std::vector<std::string> codes;
    for (const DiagnosticRow& d : diags)
        codes.push_back(d.code);
    return codes;
}

// A diagnostic on one line, for the messages of failures
inline std::string shown(const DiagnosticRow& d) {
    return d.level + " " + d.code + " " + d.loc.file + ":" + std::to_string(d.loc.line) + " " +
           d.message;
}

inline std::string shown(const std::vector<DiagnosticRow>& diags) {
    std::string text;
    for (const DiagnosticRow& d : diags)
        text += shown(d) + "\n";
    return text;
}

// The lines of `diags`; a test failure for a diagnostic with no location
inline std::vector<std::uint32_t> lines_of(const std::vector<DiagnosticRow>& diags) {
    std::vector<std::uint32_t> lines;
    for (const DiagnosticRow& d : diags) {
        EXPECT_TRUE(d.has_loc) << shown(d);
        lines.push_back(d.loc.line);
    }
    return lines;
}

// The level and line of each of `diags`
inline std::vector<std::pair<std::string, std::uint32_t>> levels_and_lines(
    const std::vector<DiagnosticRow>& diags) {
    std::vector<std::pair<std::string, std::uint32_t>> out;
    const std::vector<std::uint32_t> lines = lines_of(diags);
    for (std::size_t i = 0; i < diags.size(); ++i)
        out.emplace_back(diags[i].level, lines[i]);
    return out;
}

// ----------------------------------------------------------------- answers

inline bool contains(std::string_view text, std::string_view part) {
    return text.find(part) != std::string_view::npos;
}

inline bool starts_with(std::string_view text, std::string_view head) {
    return text.substr(0, head.size()) == head;
}

inline bool ends_with(std::string_view text, std::string_view tail) {
    return text.size() >= tail.size() && text.substr(text.size() - tail.size()) == tail;
}

// Some text of `texts` holds `part`
inline bool any_holds(const std::vector<std::string>& texts, std::string_view part) {
    return std::any_of(texts.begin(), texts.end(),
                       [&](const std::string& text) { return contains(text, part); });
}

inline std::string joined(const std::vector<std::string>& texts, std::string_view between = "; ") {
    std::string text;
    for (const std::string& part : texts) {
        if (!text.empty()) text += between;
        text += part;
    }
    return text;
}

// `text` with every `from` replaced by `to`
inline std::string replaced(std::string text, std::string_view from, std::string_view to) {
    for (std::size_t at = text.find(from); at != std::string::npos;
         at = text.find(from, at + to.size())) {
        text.replace(at, from.size(), to);
    }
    return text;
}

inline std::string lower(std::string text) {
    for (char& ch : text)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return text;
}

inline bool same_letters(std::string_view a, std::string_view b) {
    return a.size() == b.size() && lower(std::string(a)) == lower(std::string(b));
}

// `text` `count` times
inline std::string repeated(std::string_view text, std::size_t count) {
    std::string out;
    for (std::size_t k = 0; k < count; ++k)
        out += text;
    return out;
}

// `count` times `part`, joined by `between`
inline std::string chain_of(std::string_view part, std::size_t count, std::string_view between) {
    std::string out;
    for (std::size_t k = 0; k < count; ++k) {
        if (k > 0) out += between;
        out += part;
    }
    return out;
}

// The value of an optional field (`has` with `value`)
template <class T>
std::optional<T> opt(bool has, const T& value) {
    return has ? std::optional<T>(value) : std::nullopt;
}

inline std::optional<double> value_of(const Resolved& r) { return opt(r.has_value, r.value); }

// The item named `name` (any letter case) of `items`; a test failure, and an
// empty item, when there is none
template <class T>
const T& named(const std::vector<T>& items, std::string_view name) {
    for (const T& item : items) {
        if (same_letters(item.name, name)) return item;
    }
    ADD_FAILURE() << "no item `" << name << "`";
    static const T none{};
    return none;
}

// Some item of `items` is named `name` (any letter case)
template <class T>
bool has_named(const std::vector<T>& items, std::string_view name) {
    return std::any_of(items.begin(), items.end(),
                       [&](const T& item) { return same_letters(item.name, name); });
}

// The names of `items`
template <class T>
std::vector<std::string> names_of(const std::vector<T>& items) {
    std::vector<std::string> names;
    for (const T& item : items)
        names.push_back(item.name);
    return names;
}

// The total of `type` in `totals`, if it is there
inline std::optional<std::uint64_t> total_of(const std::map<std::string, std::uint64_t>& totals,
                                             std::string_view type) {
    const auto found = totals.find(std::string(type));
    if (found == totals.end()) return std::nullopt;
    return found->second;
}

// (element in lower case, pin role) of each connection
inline std::vector<std::pair<std::string, std::string>> pins(const NetInfo& info) {
    std::vector<std::pair<std::string, std::string>> out;
    for (const Conn& c : info.connections.items) {
        out.emplace_back(lower(c.element), c.pin_role);
    }
    return out;
}

using Pairs = std::vector<std::pair<std::string, std::string>>;

// The file name of `path`
inline std::string file_name(const std::string& path) {
    return std::filesystem::path(path).filename().string();
}

// ----------------------------------------------------------------- numbers

// `a` and `b` differ by at most `rel` times the larger magnitude
inline bool close_rel(double a, double b, double rel) {
    return std::abs(a - b) <= rel * std::max(std::abs(a), std::abs(b));
}

// `a` and `b` agree to 12 digits: a number the engine computes, against the
// same number written in the test
inline bool close(double a, double b) { return close_rel(a, b, 1e-12); }

// The golden tolerance: |got - want| <= 2e-4 * max(|want|, 1e-30). The
// listings of HSPICE print 5 digits.
inline bool close_golden(double got, double want) {
    return std::abs(got - want) <= 2e-4 * std::max(std::abs(want), 1e-30);
}

} // namespace query_kit
