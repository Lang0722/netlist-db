// The loop of a session, the texts of the editor and the parses of their
// decks, and the diagnostics.
#include "lsp/session.h"

#include <algorithm>
#include <exception>
#include <filesystem>
#include <system_error>
#include <thread>
#include <utility>

#include "deck/paths.h"
#include "language/split.h"
#include "lsp/changes.h"
#include "lsp/protocol.h"
#include "lsp/rpc.h"
#include "lsp/uri.h"

namespace spice::lsp {

namespace {

// The most diagnostics that are published for a file that is not open (a
// library can have one warning for each of its lines)
constexpr std::size_t kMaxIncludedDiagnostics = 100;

// The most files that are not open that one deck publishes diagnostics for
constexpr std::size_t kMaxIncludedFiles = 50;

// A request about a long text waits longer for its deck: one second more for
// so many bytes of it (the parse of them takes less, also on a busy computer)
constexpr std::size_t kBytesOfASecond = std::size_t{8} * 1024 * 1024;

// The error code that the protocol adds to those of JSON-RPC
constexpr std::int64_t kRequestCancelled = -32800;

// The file beside `path` that includes the parts of its split, when `path` is
// a part and the file is there (canonical); else empty
std::string split_top_of(const std::string& path) {
    std::filesystem::path part(path);
    std::string top = language::split_top(part.filename().string());
    if (top.empty()) return {};
    std::filesystem::path beside = part.parent_path() / top;
    std::error_code error;
    if (!std::filesystem::is_regular_file(beside, error)) return {};
    return real_path(beside.string());
}

} // namespace

Session::Session(std::chrono::milliseconds patience)
    : patience_(patience), events_(std::make_shared<Events>()) {}

void Session::run(std::istream& input, std::ostream& output) {
    read_on_a_thread(input);
    bool input_ended = false;
    for (;;) {
        std::optional<Clock::time_point> deadline = next_deadline();
        Event event;
        bool arrived = true;
        if (deadline) {
            arrived = events_->pop_until(*deadline, event);
        } else if (!input_ended) {
            event = events_->pop();
        } else if (parsing_.empty() || !events_->pop_until(Clock::now() + patience_, event)) {
            // (the parses that run still have diagnostics to publish)
            break;
        }
        std::vector<std::string> out;
        // a deck or an evaluation that arrived can answer the requests that
        // wait for it
        std::optional<Wait> answers;
        bool exit = false;
        if (arrived) {
            switch (event.kind) {
            case Event::Kind::Message: exit = handle(event.message, out); break;
            case Event::Kind::Loaded:
                evaluations_.ended(event.loaded);
                answers = Wait{Wait::For::Evaluation, event.loaded};
                break;
            case Event::Kind::Parsed:
                answers = Wait{Wait::For::Deck, EvalKey{event.deck.root, ""}};
                parsed(std::move(event.deck), out);
                break;
            case Event::Kind::InputEnd: input_ended = true; break;
            }
        }
        answer_pending(answers, out);
        for (const std::string& reply : out) write_message(output, reply);
        if (exit) break;
    }
}

void Session::read_on_a_thread(std::istream& input) {
    // (a read of a stream flushes the stream tied to it, as `std::cin` is tied
    // to `std::cout`: the thread that reads would flush the output while the
    // loop writes it, and an answer would leave broken)
    input.tie(nullptr);
    std::thread([&input, events = events_] {
        Event event;
        event.kind = Event::Kind::Message;
        while (read_message(input, event.message) == Read::Message) {
            events->push(std::move(event));
            event = Event();
            event.kind = Event::Kind::Message;
        }
        events->push(Event());
    }).detach();
}

bool Session::handle(const Value& message, std::vector<std::string>& out) {
    const std::string* named = message["method"].string();
    std::string method = named != nullptr ? *named : "";
    const Value& params = message["params"];
    if (message.has("id")) {
        // (else a response to a request of the server: it sends none)
        if (method.empty()) return false;
        const Value& id = message["id"];
        std::string reply;
        Wait wait;
        if (answer(id, method, params, Patience::Waits, reply, wait)) {
            out.push_back(std::move(reply));
        } else {
            pending_.push_back(Pending{id, method, params, Clock::now() + patience(), wait});
        }
        return false;
    }
    if (method == "exit") return true;
    if (method == "$/cancelRequest") {
        const Value& id = params["id"];
        auto cancelled = std::find_if(pending_.begin(), pending_.end(),
                                      [&](const Pending& request) { return request.id == id; });
        if (cancelled != pending_.end()) {
            pending_.erase(cancelled);
            out.push_back(error_response(id, kRequestCancelled, "cancelled"));
        }
        return false;
    }
    notify(method, params, out);
    return false;
}

bool Session::answer(const Value& id, const std::string& method, const Value& params,
                     Patience patience, std::string& reply, Wait& wait) {
    JsonWriter json;
    begin_response(json, id);
    Outcome outcome = Outcome::Written;
    // (a failure of one answer does not end the session: the editor is told)
    try {
        outcome = request(method, params, patience, json, wait);
    } catch (const std::exception& error) {
        report_failure(method, error);
        reply = error_response(id, query::kInternalError, method + " failed");
        return true;
    }
    switch (outcome) {
    case Outcome::Written:
        json.end_object();
        reply = json.take();
        return true;
    case Outcome::NoMethod:
        reply = error_response(id, query::kMethodNotFound, "no method " + method);
        return true;
    case Outcome::Waits:
        if (wait.what == Wait::For::Evaluation) start_evaluation(wait.key);
        return false;
    }
    return false;
}

std::chrono::milliseconds Session::patience() const {
    std::size_t bytes = 0;
    for (const auto& document : documents_) bytes += document.second.text->size();
    return patience_ + std::chrono::seconds(bytes / kBytesOfASecond);
}

std::optional<Session::Clock::time_point> Session::next_deadline() const {
    std::optional<Clock::time_point> next;
    for (const Pending& request : pending_) {
        if (!next || request.deadline < *next) next = request.deadline;
    }
    return next;
}

void Session::answer_pending(const std::optional<Wait>& arrived, std::vector<std::string>& out) {
    Clock::time_point now = Clock::now();
    auto due = [&](const Pending& request) {
        return now >= request.deadline || (arrived && *arrived == request.waits_for);
    };
    if (std::none_of(pending_.begin(), pending_.end(), due)) return;
    std::vector<Pending> waiting = std::move(pending_);
    pending_.clear();
    for (Pending& request : waiting) {
        if (!due(request)) {
            pending_.push_back(std::move(request));
            continue;
        }
        Patience patience = now >= request.deadline ? Patience::Over : Patience::Waits;
        std::string reply;
        if (answer(request.id, request.method, request.params, patience, reply,
                   request.waits_for)) {
            out.push_back(std::move(reply));
        } else {
            pending_.push_back(std::move(request));
        }
    }
}

void Session::start_evaluation(const EvalKey& key) {
    auto deck = decks_.find(key.root);
    if (deck == decks_.end()) return;
    std::shared_ptr<Events> events = events_;
    evaluations_.start(key, deck->second.language, [events, key] {
        Event loaded;
        loaded.kind = Event::Kind::Loaded;
        loaded.loaded = key;
        events->push(std::move(loaded));
    });
}

void Session::notify(const std::string& method, const Value& params,
                     std::vector<std::string>& out) {
    if (method == "workspace/didChangeConfiguration") {
        set_call_listing(params["settings"]);
        return;
    }
    const std::string* uri = params["textDocument"]["uri"].string();
    std::string path;
    if (uri == nullptr || !path_of_uri(*uri, path)) return;
    path = real_path(path);
    if (method == "textDocument/didOpen") {
        const std::string* text = params["textDocument"]["text"].string();
        show(*uri, path, text != nullptr ? *text : std::string(), out);
    } else if (method == "textDocument/didChange") {
        auto open = documents_.find(*uri);
        if (open == documents_.end()) return;
        show(*uri, path, changed_text(*open->second.text, params["contentChanges"].elements()),
             out);
    } else if (method == "textDocument/didSave") {
        // (the files on the disk may be new too)
        touch(path);
        parse_readers(path);
    } else if (method == "textDocument/didClose") {
        auto closed = documents_.extract(*uri);
        if (closed.empty()) return;
        out.push_back(publish_diagnostics(*uri, nullptr, {}));
        included_.erase(*uri);
        leave(*uri, closed.mapped().path, out);
    }
}

void Session::set_call_listing(const Value& options) {
    if (std::optional<bool> by_line = options["callHierarchyInstances"].boolean()) {
        calls_by_line_ = *by_line;
    }
}

void Session::touch(const std::string& path) { changed_at_[path] = ++clock_; }

void Session::show(const std::string& uri, const std::string& path, std::string text,
                   std::vector<std::string>& out) {
    Document& document = documents_[uri];
    const std::string before = std::exchange(document.path, path);
    document.text = std::make_shared<const std::string>(std::move(text));
    uris_[path] = uri;
    if (before != path) {
        std::string top = split_top_of(path);
        if (!top.empty()) split_tops_[path] = top;
        if (!before.empty()) leave(uri, before, out);
    }
    touch(path);
    parse_readers(path);
}

void Session::leave(const std::string& uri, const std::string& path,
                    std::vector<std::string>& out) {
    auto stands = uris_.find(path);
    if (stands == uris_.end() || stands->second != uri) return;
    auto other = std::find_if(documents_.begin(), documents_.end(),
                              [&](const auto& one) { return one.second.path == path; });
    touch(path);
    if (other != documents_.end()) {
        stands->second = other->first;
    } else {
        uris_.erase(stands);
        auto split_top = split_tops_.extract(path);
        release(path, out);
        if (!split_top.empty()) release(split_top.mapped(), out);
    }
    parse_readers(path);
}

Buffers Session::texts() const {
    Buffers buffers;
    for (const auto& [path, uri] : uris_) buffers[path] = documents_.at(uri).text;
    return buffers;
}

void Session::parse_readers(const std::string& path) {
    auto top = split_tops_.find(path);
    std::vector<std::string> roots{path};
    if (top != split_tops_.end()) roots.push_back(top->second);
    for (const auto& deck : decks_) {
        bool listed = std::find(roots.begin(), roots.end(), deck.first) != roots.end();
        if (!listed && !deck.second.files_of(path).empty()) roots.push_back(deck.first);
    }
    for (const std::string& root : roots) start_parse(root);
}

bool Session::held(const std::string& root) const {
    if (uris_.count(root) != 0) return true;
    return std::any_of(split_tops_.begin(), split_tops_.end(),
                       [&](const auto& part) { return part.second == root; });
}

void Session::release(const std::string& root, std::vector<std::string>& out) {
    if (held(root)) return;
    auto deck = decks_.extract(root);
    if (!deck.empty()) free_deck(std::move(deck.mapped()));
    evaluations_.forget(root);
    publish_included(out);
}

void Session::start_parse(const std::string& root) {
    if (!held(root)) return;
    auto [parsing, starts] = parsing_.emplace(root, false);
    if (!starts) {
        parsing->second = true;
        return;
    }
    auto buffers = std::make_shared<const Buffers>(texts());
    std::shared_ptr<const query::Parsed> before;
    if (const auto deck = decks_.find(root); deck != decks_.end()) {
        before = deck->second.language->parsed();
    }
    std::thread([root, buffers, uris = uris_, revision = clock_, before = std::move(before),
                 events = events_]() mutable {
        Event parsed;
        parsed.kind = Event::Kind::Parsed;
        // (a parse that fails leaves the deck that was there)
        try {
            parsed.deck = load_deck(root, buffers, uris, revision, std::move(before));
        } catch (const std::exception& error) {
            report_failure("the parse of " + root, error);
            parsed.deck = Deck();
            parsed.deck.root = root;
        }
        events->push(std::move(parsed));
    }).detach();
}

void Session::parsed(Deck deck, std::vector<std::string>& out) {
    const std::string root = deck.root;
    auto ended = parsing_.extract(root);
    const bool again = !ended.empty() && ended.mapped();
    // (the document was closed while its deck was parsed)
    if (!held(root)) return free_deck(std::move(deck));
    // (a parse that failed is made again for a new text only: the same text
    // would fail again)
    if (deck.language == nullptr) {
        if (again) start_parse(root);
        return;
    }
    std::vector<const editor::Fault*> own;
    for (const editor::Fault& fault : deck.language->document().faults) {
        if (deck.files[fault.file].path == root) own.push_back(&fault);
    }
    auto uri = uris_.find(root);
    if (uri != uris_.end()) {
        out.push_back(publish_diagnostics(uri->second, &deck, own));
        // a long text is held once: by the deck, unless the parser reads it in
        // another form than the editor has it
        std::shared_ptr<const std::string>& text = documents_.at(uri->second).text;
        if (auto same = deck.own_text(*text)) text = std::move(same);
    }
    evaluations_.forget(root);
    auto kept = decks_.find(root);
    if (kept == decks_.end()) {
        kept = decks_.emplace(root, std::move(deck)).first;
    } else {
        std::swap(kept->second, deck);
        free_deck(std::move(deck));
    }
    publish_included(out);
    // a text of the deck changed after the parse read it (also a file that
    // only this parse found the deck to include)
    if (again || is_behind(kept->second)) start_parse(root);
}

bool Session::is_behind(const Deck& deck) const {
    std::uint64_t changed = 0;
    for (const DeckFile& file : deck.files) {
        auto at = changed_at_.find(file.path);
        if (at != changed_at_.end()) changed = std::max(changed, at->second);
    }
    return deck.revision < changed;
}

std::map<std::string, std::vector<const editor::Fault*>> Session::included_faults(
    const Deck& deck) const {
    std::map<std::string, std::vector<const editor::Fault*>> by_uri;
    for (const editor::Fault& fault : deck.language->document().faults) {
        const DeckFile& file = deck.files[fault.file];
        if (uris_.count(file.path) != 0) continue;
        if (by_uri.count(file.uri) == 0 && by_uri.size() >= kMaxIncludedFiles) continue;
        std::vector<const editor::Fault*>& found = by_uri[file.uri];
        if (found.size() < kMaxIncludedDiagnostics) found.push_back(&fault);
    }
    return by_uri;
}

void Session::publish_included(std::vector<std::string>& out) {
    // (of several decks that include a file, the first one gives its faults)
    std::map<std::string, std::string> now;
    for (const auto& deck : decks_) {
        for (const auto& found : included_faults(deck.second)) {
            now.emplace(found.first, publish_diagnostics(found.first, &deck.second, found.second));
        }
    }
    for (const auto& message : now) {
        if (included_[message.first] != message.second) out.push_back(message.second);
    }
    for (const auto& before : included_) {
        if (now.count(before.first) != 0) continue;
        // (a file that was opened since has the diagnostics of its own
        // document)
        bool open = documents_.count(before.first) != 0;
        if (!open) out.push_back(publish_diagnostics(before.first, nullptr, {}));
    }
    included_ = std::move(now);
}

} // namespace spice::lsp
