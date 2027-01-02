// A session of the server: the documents that the editor has open, the deck
// of each one, and the answer to each message.
//
// The session is one loop over events: a message of the editor, a deck that a
// thread parsed, or an evaluation that a thread loaded. The loop never parses
// and never waits: a change of a text starts the parse of the decks that read
// it, and a request that needs a deck or an evaluation that is not there yet
// is kept and answered when it arrives, so an answer is never one of an older
// text. The other messages are answered meanwhile.
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <istream>
#include <map>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "editor/places.h"
#include "language/answers.h"
#include "lsp/deck.h"
#include "lsp/evaluations.h"
#include "lsp/events.h"
#include "query/json_value.h"
#include "query/json.h"

namespace spice::lsp {

class Session {
  public:
    // How long a request waits for a deck or an evaluation by default (longer
    // when the texts are long); then it is answered with what is there (the
    // deck of an older text, no values)
    static constexpr std::chrono::milliseconds kPatience{5000};

    explicit Session(std::chrono::milliseconds patience = kPatience);

    // Answers the messages of `input` on `output` until `exit`, or until the
    // input ends and the requests that wait are answered. `input` is read on a
    // thread of its own, to its end or to the end of the program.
    void run(std::istream& input, std::ostream& output);

  private:
    using Clock = Events::Clock;
    using JsonWriter = query::JsonWriter;

    // Whether a request still waits for a deck or an evaluation
    enum class Patience {
        Waits,
        Over, // its time is over: it is answered with what is there
    };

    // What a request waits for: the deck of the document `key.root`, which is
    // being parsed, or the evaluation `key`, which is being loaded
    struct Wait {
        enum class For { Deck, Evaluation };
        For what = For::Deck;
        EvalKey key;

        bool operator==(const Wait& other) const {
            return what == other.what && key == other.key;
        }
    };

    enum class Outcome { Written, Waits, NoMethod };

    // A request that waits
    struct Pending {
        Value id;
        std::string method;
        Value params;
        Clock::time_point deadline;
        Wait waits_for;
    };

    // A document that the editor has open: its file, a canonical path, and its
    // text
    struct Document {
        std::string path;
        std::shared_ptr<const std::string> text;
    };

    // The document `path` in a deck that holds it: the deck and its file
    using DocumentIn = std::pair<const Deck*, std::uint32_t>;

    // The document and the position of a request
    struct Cursor {
        const Deck* deck = nullptr; // of the document
        // The document in each deck that holds it, its own first
        std::vector<DocumentIn> documents;
        editor::TextPlace at; // as the engine counts the columns
    };

    // For the facts that an answer about `documents` waits for
    static Wait wait_for_facts(const std::vector<DocumentIn>& documents,
                               const language::Waits& waits);

    // The place of an entry of a tree that an answer gave
    struct EntryPlace {
        DocumentIn document;
        editor::TextPlace at;
    };

    // session.cc: the loop, the texts and their parses, the diagnostics

    void read_on_a_thread(std::istream& input);
    // Handles `message`; the messages to send go to `out`. True for `exit`.
    bool handle(const Value& message, std::vector<std::string>& out);
    // The reply to the request `id` in `reply`; false: it waits for `wait`
    // (the load of an evaluation is started)
    bool answer(const Value& id, const std::string& method, const Value& params,
                Patience patience, std::string& reply, Wait& wait);
    // How long a request that comes now waits
    std::chrono::milliseconds patience() const;
    // The next time that is over for a request that waits
    std::optional<Clock::time_point> next_deadline() const;
    // Answers the requests that wait whose time is over, and those that wait
    // for `arrived`.
    void answer_pending(const std::optional<Wait>& arrived, std::vector<std::string>& out);
    void start_evaluation(const EvalKey& key);
    void notify(const std::string& method, const Value& params, std::vector<std::string>& out);
    // Takes how `options` (of `initialize`, or the ones that changed since)
    // wants the calls of a cell listed, when it says.
    void set_call_listing(const Value& options);
    void touch(const std::string& path);
    // The document `uri` is the file `path` and has the text `text`: it was
    // opened or changed. It stands for the file from now on.
    void show(const std::string& uri, const std::string& path, std::string text,
              std::vector<std::string>& out);
    // The document `uri` is no longer the file `path`: it was closed, or it is
    // a link that leads to another file now. Another document of the file
    // stands for it, or else what is on the disk.
    void leave(const std::string& uri, const std::string& path, std::vector<std::string>& out);
    // The text of the document that stands for each open file
    Buffers texts() const;
    // Starts the parse of the decks that read `path`: the deck of the document
    // itself, the deck of the file that includes it when it is a part of a
    // split, and the other decks that include it.
    void parse_readers(const std::string& path);
    // Whether the session holds the deck of `root`: it is open, or a part of
    // its split is (see `split_tops_`)
    bool held(const std::string& root) const;
    // Forgets the deck of `root` and the diagnostics that it published, when
    // the session no longer holds it
    void release(const std::string& root, std::vector<std::string>& out);
    // Starts the parse of the deck of `root`, which the session holds, on a thread,
    // for the texts as they are now. While one runs, one more is noted for the
    // end of it: the texts changed since it started.
    void start_parse(const std::string& root);
    // Takes the deck that a thread parsed: publishes its diagnostics, and
    // starts the parse again when a text that it reads changed meanwhile.
    void parsed(Deck deck, std::vector<std::string>& out);
    // Whether a text that `deck` reads changed after its parse read it
    bool is_behind(const Deck& deck) const;
    // The faults of the files of `deck` that are not open in the editor, by
    // URI: what the parser could not read in a file that the document
    // includes is a fault of the deck too. An open file has the diagnostics of
    // its own document.
    std::map<std::string, std::vector<const editor::Fault*>> included_faults(
        const Deck& deck) const;
    // Publishes the faults of the files that the decks include, where they
    // changed, and takes back those of a file that has none now.
    void publish_included(std::vector<std::string>& out);

    // requests.cc: the answers. Each one writes its result to `json` and
    // gives true, or gives false with what it waits for in `wait`.

    Outcome request(const std::string& method, const Value& params, Patience patience,
                    JsonWriter& json, Wait& wait);
    void initialize(const Value& params, JsonWriter& json);
    void folding(const Value& params, JsonWriter& json) const;
    bool document_symbols(const Value& params, Patience patience, JsonWriter& json,
                          Wait& wait) const;
    // An answer about a place of a document
    using CursorAnswer = bool (Session::*)(const Value& params, const Cursor& cursor,
                                           Patience patience, JsonWriter& json,
                                           Wait& wait) const;
    // `answer` for the place of `params`; null when it has none (see `cursor_of`)
    bool at_cursor(CursorAnswer answer, const Value& params, Patience patience, JsonWriter& json,
                   Wait& wait) const;
    bool definition(const Value& params, const Cursor& cursor, Patience patience,
                    JsonWriter& json, Wait& wait) const;
    bool references(const Value& params, const Cursor& cursor, Patience patience,
                    JsonWriter& json, Wait& wait) const;
    bool highlights(const Value& params, const Cursor& cursor, Patience patience,
                    JsonWriter& json, Wait& wait) const;
    bool hover(const Value& params, const Cursor& cursor, Patience patience,
               JsonWriter& json, Wait& wait) const;
    bool call_item(const Value& params, const Cursor& cursor, Patience patience,
                   JsonWriter& json, Wait& wait) const;
    bool net_item(const Value& params, const Cursor& cursor, Patience patience,
                  JsonWriter& json, Wait& wait) const;
    bool calls(const Value& params, bool outgoing, Patience patience, JsonWriter& json,
               Wait& wait) const;
    bool net_steps(const Value& params, bool up, Patience patience, JsonWriter& json,
                   Wait& wait) const;
    bool inlay_hints(const Value& params, Patience patience, JsonWriter& json, Wait& wait) const;

    // The deck of the open document `path`, of the texts as they are now
    // (null when there is none); false while it is parsed. A request whose
    // time is over takes the deck that is there, of an older text.
    bool current_deck(const std::string& path, Patience patience, const Deck*& deck,
                      Wait& wait) const;
    // False while a deck is parsed that may read the document `path`: one
    // that read it before, and one of a document that was not parsed yet.
    // What is asked about a word of `path` is looked for in those decks too
    // (a file opened for itself lacks what the deck that includes it
    // defines). A request whose time is over does not wait.
    bool readers_parsed(const std::string& path, Patience patience, Wait& wait) const;
    // The document and the position of `params`; none for a document that is
    // not open
    bool cursor_of(const Value& params, Patience patience, std::optional<Cursor>& cursor,
                   Wait& wait) const;
    // The place of `entry`, an entry of a tree that an answer gave: a position
    // of a file in the deck of an open document. None when the entry cannot be
    // read, the deck is closed, or it does not hold the file.
    bool entry_place(const Value& entry, Patience patience, std::optional<EntryPlace>& place,
                     Wait& wait) const;
    // The document `path` in each deck that holds it (its first file), the
    // deck `deck` first; none when that deck does not hold it.
    std::vector<DocumentIn> documents(const Deck& deck, const std::string& path) const;

    std::chrono::milliseconds patience_;
    // The open documents, by URI
    std::map<std::string, Document> documents_;
    // The document that stands for each open file: its URI, as the editor names
    // it, by canonical path. (One file can be open under two names, by a link.
    // Then it is the document that changed last.) The answers name the files as
    // the editor does.
    Uris uris_;
    // The deck of each open document, by canonical path, and of each file that
    // includes the parts of a split of which a part is open
    std::map<std::string, Deck> decks_;
    // The file that includes the parts (`big.split.sp`) of each open document
    // that is a part of a split (`big.split.004.sp`): a part is read in the
    // deck of the whole netlist too, so its names find the definitions of the
    // other parts, also when that file is not open
    std::unordered_map<std::string, std::string> split_tops_;
    // The parses that run on threads, by the document of their deck, and
    // whether a text changed since: the deck is parsed again after it
    std::map<std::string, bool> parsing_;
    // The diagnostics published for the files that are not open, by URI
    std::map<std::string, std::string> included_;
    // Counts the changes of the texts, and the count at the last change of
    // each file
    std::uint64_t clock_ = 0;
    std::unordered_map<std::string, std::uint64_t> changed_at_;
    Evaluations evaluations_;
    std::vector<Pending> pending_;
    std::shared_ptr<Events> events_;
    // Whether the editor wants values shown in the text, and the port names
    // of the nodes of X lines
    bool inlay_hints_ = true;
    bool pin_names_ = true;
    // The most folds that the editor shows
    std::size_t fold_limit_ = SIZE_MAX;
    // Whether the editor wants the calls of a cell listed one for each X line,
    // else one for each cell
    bool calls_by_line_ = false;
};

} // namespace spice::lsp
