// The helpers of the tests of the queries: decks loaded for a test, the
// answers of the queries (a query that is to succeed and fails, fails the
// test), diagnostics and number comparisons.
#pragma once

#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "query/analyses.h"
#include "query/devices.h"
#include "query/diagnostics.h"
#include "query/element_info.h"
#include "query/instances_of.h"
#include "query/json.h"
#include "query/level_info.h"
#include "query/net_info.h"
#include "query/net_summary.h"
#include "query/resolve_element.h"
#include "query/resolve_model.h"
#include "query/resolve_param.h"
#include "query/session.h"
#include "query/subckts.h"
#include "query/summary.h"
#include "query/trace_net.h"
#include "query/trace_signal.h"
#include "test_kit.h"

namespace query_kit {

using namespace spice::query;
using namespace test_kit;

// ------------------------------------------------------------------- JSON

// The JSON value of the file `path`
inline Json json_file(const std::string& path) { return json_of(read_file(path)); }

// The JSON of `answer`, as the engine writes it
template <class T>
Json json(const T& answer) {
    return json_of(to_json(answer));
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
    Reply<Analyses> analyses(const Page& page = Page()) const {
        return ask<Analyses>([&](auto& answer, auto& error) {
            return spice::query::analyses(*session_, page, answer, error);
        });
    }
    Reply<Devices> devices(std::string_view path, std::string_view kind, const Page& page,
                           const std::vector<std::string>& nets = {}) const {
        return ask<Devices>([&](auto& answer, auto& error) {
            return spice::query::devices(*session_, path, kind, nets, page, answer, error);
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
    Reply<SignalTraceInfo> trace_signal(std::string_view scope_path, std::string_view net,
                                        const SignalTraceOptions& options = {},
                                        const Page& page = Page()) const {
        return ask<SignalTraceInfo>([&](auto& answer, auto& error) {
            return spice::query::trace_signal(*session_, scope_path, net, options, page, answer,
                                              error);
        });
    }
    Reply<NetSummary> net_summary(std::string_view scope_path, std::string_view net,
                                  const Page& page = Page()) const {
        return ask<NetSummary>([&](auto& answer, auto& error) {
            return spice::query::net_summary(*session_, scope_path, net, page, answer, error);
        });
    }
    Reply<LevelInfo> level_info(std::string_view path, const Page& page = Page()) const {
        return ask<LevelInfo>([&](auto& answer, auto& error) {
            return spice::query::level_info(*session_, path, page, answer, error);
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

    std::unique_ptr<Session> session_;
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

// As HSPICE prints a value: |got - want| <= 2e-4 * max(|want|, 1e-30). The
// listings of HSPICE print 5 digits.
inline bool close_to_hspice(double got, double want) {
    return std::abs(got - want) <= 2e-4 * std::max(std::abs(want), 1e-30);
}

} // namespace query_kit
