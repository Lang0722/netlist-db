// Sessions of the language server on small decks, as the tests drive them:
// the messages of an editor go in, and the answers are read as the protocol
// writes them.
#pragma once

#include <gtest/gtest.h>

#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <istream>
#include <mutex>
#include <ostream>
#include <sstream>
#include <streambuf>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include "lsp/json.h"
#include "lsp/rpc.h"
#include "lsp/session.h"
#include "lsp/uri.h"
#include "query/json.h"
#include "temp_folder.h"

namespace spice::lsp {

// (how GoogleTest shows a value)
inline void PrintTo(const Value& value, std::ostream* out) { *out << to_json(value); }

} // namespace spice::lsp

namespace lsp_test {

using spice::lsp::Value;

// How long a request of a test waits for a deck or an evaluation: the
// answers are those of the decks and their values, also on a slow machine
constexpr std::chrono::milliseconds kPatience{10 * 60 * 1000};

// The value of the JSON text `text`
inline Value json(std::string_view text) {
    Value value;
    EXPECT_TRUE(spice::lsp::parse_json(text, value)) << text;
    return value;
}

// `text` as a JSON string
inline std::string json_string(std::string_view text) {
    spice::query::JsonWriter json;
    json.string(text);
    return json.take();
}

inline std::string text_of(const Value& value) { return spice::lsp::to_json(value); }

inline const char* const kTop =
    "* top deck\n"
    ".include 'cells.inc'\n"
    ".lib 'models.lib' tt\n"
    ".param vdd_v=1.8 half='vdd_v/2'\n"
    "x1 in out vdd 0 inv wn=2u\n"
    "r1 out 0 'half*1k'\n"
    "m1 out in 0 0 nch w=1u\n"
    ".subckt local a b\n"
    "r1 a b 1k\n"
    ".ends\n"
    "x2 in out local\n"
    "r9 a\n"
    ".end\n";

inline const char* const kCells =
    ".subckt inv a y vdd vss wn=1u\n"
    "mn y a vss vss nch w=wn\n"
    "mp y a vdd vdd pch w='wn*2'\n"
    ".ends inv\n";

inline const char* const kModels =
    ".lib tt\n"
    ".model nch nmos level=1\n"
    ".model pch pmos level=1\n"
    ".endl tt\n"
    ".lib ff\n"
    ".model nch nmos level=2\n"
    ".endl ff\n";

// A folder of the three files above, removed with the value
class Folder {
  public:
    Folder() {
        folder_.write("top.sp", kTop);
        folder_.write("cells.inc", kCells);
        folder_.write("models.lib", kModels);
        path_ = spice::lsp::canonical(folder_.path().string());
    }

    // Its canonical path
    const std::string& path() const { return path_; }
    std::string file(const std::string& name) const { return path_ + "/" + name; }
    std::string uri(const std::string& name) const { return spice::lsp::uri_of(file(name)); }
    void write(const std::string& name, const std::string& text) const {
        folder_.write(name, text);
    }

  private:
    TempFolder folder_;
    std::string path_;
};

// The messages of a server
class Answers {
  public:
    explicit Answers(std::vector<std::string> texts) : texts_(std::move(texts)) {
        for (const std::string& text : texts_) messages_.push_back(json(text));
    }

    const std::vector<Value>& messages() const { return messages_; }
    // Each message as JSON text, as the server wrote it
    const std::vector<std::string>& texts() const { return texts_; }

    // The result of the request `id`
    const Value& result(std::uint64_t id) const {
        for (const Value& message : messages_) {
            if (message["id"].natural() == id) return message["result"];
        }
        ADD_FAILURE() << "no answer to the request " << id;
        return missing_;
    }

    // The last diagnostics published for `uri`
    const Value& diagnostics(const std::string& uri) const {
        for (auto message = messages_.rbegin(); message != messages_.rend(); ++message) {
            const Value& params = (*message)["params"];
            if (is_publish(*message) && params["uri"].string() && *params["uri"].string() == uri) {
                return params["diagnostics"];
            }
        }
        ADD_FAILURE() << "no diagnostics for " << uri;
        return missing_;
    }

    // The number of diagnostics of each publish for `uri`, in order
    std::vector<std::size_t> published(const std::string& uri) const {
        std::vector<std::size_t> counts;
        for (const Value& message : messages_) {
            const Value& params = message["params"];
            if (is_publish(message) && params["uri"].string() && *params["uri"].string() == uri) {
                counts.push_back(params["diagnostics"].elements().size());
            }
        }
        return counts;
    }

  private:
    static bool is_publish(const Value& message) {
        const std::string* method = message["method"].string();
        return method != nullptr && *method == "textDocument/publishDiagnostics";
    }

    std::vector<std::string> texts_;
    std::vector<Value> messages_;
    Value missing_;
};

// The messages of the stream `input`, each as its JSON text
inline std::vector<std::string> messages_of(std::istream& input) {
    std::vector<std::string> texts;
    Value message;
    while (spice::lsp::read_message(input, message) == spice::lsp::Read::Message) {
        texts.push_back(text_of(message));
    }
    return texts;
}

// The JSON text of a message of the editor
inline std::string notification(const std::string& method, const std::string& params) {
    return R"({"jsonrpc":"2.0","method":)" + json_string(method) + R"(,"params":)" + params + "}";
}

inline std::string document(const std::string& uri) {
    return R"({"textDocument":{"uri":)" + json_string(uri) + "}}";
}

inline std::string open_params(const std::string& uri, const std::string& text) {
    return R"({"textDocument":{"uri":)" + json_string(uri) + R"(,"text":)" + json_string(text) +
           "}}";
}

inline std::string change_params(const std::string& uri, const std::string& text) {
    return R"({"textDocument":{"uri":)" + json_string(uri) + R"(},"contentChanges":[{"text":)" +
           json_string(text) + "}]}";
}

// The params of a request about the position `line`, `character` of `uri`
inline std::string position_params(const std::string& uri, std::uint32_t line,
                                   std::uint32_t character, bool declaration = true) {
    return R"({"textDocument":{"uri":)" + json_string(uri) + R"(},"position":{"line":)" +
           std::to_string(line) + R"(,"character":)" + std::to_string(character) +
           R"(},"context":{"includeDeclaration":)" + (declaration ? "true" : "false") + "}}";
}

// The messages of an editor, and their answers once `run` ran
class Batch {
  public:
    explicit Batch(std::chrono::milliseconds patience = kPatience) : patience_(patience) {}

    void send(const std::string& message) {
        std::ostringstream framed;
        spice::lsp::write_message(framed, message);
        input_ += framed.str();
    }

    void notify(const std::string& method, const std::string& params) {
        send(notification(method, params));
    }

    void open(const std::string& uri, const std::string& text) {
        notify("textDocument/didOpen", open_params(uri, text));
    }

    void change(const std::string& uri, const std::string& text) {
        notify("textDocument/didChange", change_params(uri, text));
    }

    // Sends the request `method` and gives its id.
    std::uint64_t request(const std::string& method, const std::string& params) {
        ++next_id_;
        send(R"({"jsonrpc":"2.0","id":)" + std::to_string(next_id_) + R"(,"method":)" +
             json_string(method) + R"(,"params":)" + params + "}");
        return next_id_;
    }

    // A request about the position `line`, `character` of `uri`
    std::uint64_t at(const std::string& method, const std::string& uri, std::uint32_t line,
                     std::uint32_t character) {
        return request(method, position_params(uri, line, character));
    }

    // Runs a server on the messages sent so far.
    Answers run() const {
        std::istringstream input(input_);
        std::ostringstream output;
        spice::lsp::Session(patience_).run(input, output);
        std::istringstream written(output.str());
        return Answers(messages_of(written));
    }

  private:
    std::chrono::milliseconds patience_;
    std::string input_;
    std::uint64_t next_id_ = 0;
};

// A stream between two threads: what one writes, the other reads, waiting
// for it until the stream is closed.
class Pipe : public std::streambuf {
  public:
    void close() {
        std::lock_guard<std::mutex> held(lock_);
        closed_ = true;
        changed_.notify_all();
    }

  protected:
    std::streamsize xsputn(const char* text, std::streamsize count) override {
        std::lock_guard<std::mutex> held(lock_);
        written_.append(text, static_cast<std::size_t>(count));
        changed_.notify_all();
        return count;
    }

    int_type overflow(int_type c) override {
        if (traits_type::eq_int_type(c, traits_type::eof())) return traits_type::not_eof(c);
        char byte = traits_type::to_char_type(c);
        xsputn(&byte, 1);
        return c;
    }

    int_type underflow() override {
        std::unique_lock<std::mutex> held(lock_);
        changed_.wait(held, [&] { return !written_.empty() || closed_; });
        if (written_.empty()) return traits_type::eof();
        read_ = std::move(written_);
        written_.clear();
        setg(read_.data(), read_.data(), read_.data() + read_.size());
        return traits_type::to_int_type(read_[0]);
    }

  private:
    std::mutex lock_;
    std::condition_variable changed_;
    std::string written_;
    std::string read_; // what the reader reads now
    bool closed_ = false;
};

// A server that runs while the test sends: each message is sent when the
// test has read what the ones before it gave.
class Live {
  public:
    explicit Live(std::chrono::milliseconds patience = kPatience)
        : to_server_(&input_), from_server_(&output_) {
        server_ = std::thread([this, patience] {
            std::istream input(&input_);
            std::ostream output(&output_);
            spice::lsp::Session(patience).run(input, output);
            output_.close();
        });
    }

    ~Live() {
        if (server_.joinable()) end();
    }

    void notify(const std::string& method, const std::string& params) {
        spice::lsp::write_message(to_server_, notification(method, params));
    }

    // The result of the request `method`, once it is answered
    Value ask(const std::string& method, const std::string& params) {
        ++next_id_;
        spice::lsp::write_message(to_server_, R"({"jsonrpc":"2.0","id":)" +
                                                  std::to_string(next_id_) + R"(,"method":)" +
                                                  json_string(method) + R"(,"params":)" + params +
                                                  "}");
        Value message;
        while (spice::lsp::read_message(from_server_, message) == spice::lsp::Read::Message) {
            read_.push_back(text_of(message));
            if (message["id"].natural() == next_id_) return message["result"];
        }
        ADD_FAILURE() << "no answer to " << method << " before the server ends";
        return Value();
    }

    // Waits until the deck of the document `uri` is parsed, of the texts as
    // they are now: its diagnostics are published by then. (The outline is
    // asked for, and it waits for the deck.)
    void parsed(const std::string& uri) { ask("textDocument/documentSymbol", document(uri)); }

    // Ends the input; gives all the messages of the server.
    Answers end() {
        input_.close();
        for (std::string& text : messages_of(from_server_)) read_.push_back(std::move(text));
        server_.join();
        return Answers(std::move(read_));
    }

  private:
    Pipe input_;
    Pipe output_;
    std::ostream to_server_;
    std::istream from_server_;
    std::thread server_;
    std::uint64_t next_id_ = 0;
    std::vector<std::string> read_;
};

// A `Location` as (file name, line, start column, end column)
using Place = std::tuple<std::string, std::uint64_t, std::uint64_t, std::uint64_t>;

inline Place place(const Value& location) {
    std::string path;
    const std::string* uri = location["uri"].string();
    EXPECT_TRUE(uri != nullptr && spice::lsp::path_of_uri(*uri, path)) << text_of(location);
    const Value& range = location["range"];
    return {std::filesystem::path(path).filename().string(),
            range["start"]["line"].natural().value_or(UINT64_MAX),
            range["start"]["character"].natural().value_or(UINT64_MAX),
            range["end"]["character"].natural().value_or(UINT64_MAX)};
}

inline Place at(const std::string& file, std::uint64_t line, std::uint64_t start,
                std::uint64_t end) {
    return {file, line, start, end};
}

// The places of a list of locations
inline std::vector<Place> places(const Value& locations) {
    std::vector<Place> found;
    for (const Value& location : locations.elements()) found.push_back(place(location));
    EXPECT_EQ(locations.kind(), Value::Kind::Array) << text_of(locations);
    return found;
}

// The string of `value`, or "" for another value
inline std::string string_of(const Value& value) {
    const std::string* text = value.string();
    return text != nullptr ? *text : "";
}

inline std::uint64_t natural_of(const Value& value) {
    std::optional<std::uint64_t> number = value.natural();
    EXPECT_TRUE(number.has_value()) << text_of(value);
    return number.value_or(UINT64_MAX);
}

// `text` with each `from` replaced by `to`
inline std::string replaced(std::string text, const std::string& from, const std::string& to) {
    for (std::size_t at = text.find(from); at != std::string::npos;
         at = text.find(from, at + to.size())) {
        text.replace(at, from.size(), to);
    }
    return text;
}

// The bytes of the file `path`
inline std::string read_bytes(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

// The length of the UTF-8 character at byte `at` of `text`; 0 for a byte
// that starts none (an overlong form or a surrogate is never in these files)
inline std::size_t utf8_length(const std::string& text, std::size_t at) {
    unsigned char lead = static_cast<unsigned char>(text[at]);
    if (lead < 0x80) return 1;
    std::size_t length = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;
    if (lead < 0xC2 || lead > 0xF4 || at + length > text.size()) return 0;
    for (std::size_t c = 1; c < length; ++c) {
        if ((static_cast<unsigned char>(text[at + c]) & 0xC0) != 0x80) return 0;
    }
    return length;
}

inline bool is_utf8(const std::string& text) {
    for (std::size_t at = 0; at < text.size();) {
        std::size_t length = utf8_length(text, at);
        if (length == 0) return false;
        at += length;
    }
    return true;
}

// `bytes` with each byte that is not UTF-8 as U+FFFD
inline std::string utf8_lossy(const std::string& bytes) {
    std::string text;
    for (std::size_t at = 0; at < bytes.size();) {
        std::size_t length = utf8_length(bytes, at);
        if (length == 0) {
            text += "\xEF\xBF\xBD";
            at += 1;
        } else {
            text.append(bytes, at, length);
            at += length;
        }
    }
    return text;
}

// The lines of `text`, without their line breaks
inline std::vector<std::string> lines_of(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream read(text);
    for (std::string line; std::getline(read, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
    }
    return lines;
}

// The folders of the golden decks, in order
inline std::vector<std::filesystem::path> golden_cases() {
    std::vector<std::filesystem::path> folders;
    for (const auto& entry :
         std::filesystem::directory_iterator(std::string(SPICE_REPO_DIR) + "/golden/cases")) {
        folders.push_back(entry.path());
    }
    std::sort(folders.begin(), folders.end());
    return folders;
}

// The whole document as the range of an `inlayHint` request
inline std::string all_lines(const std::string& uri) {
    return R"({"textDocument":{"uri":)" + json_string(uri) +
           R"(},"range":{"start":{"line":0,"character":0},"end":{"line":999,"character":0}}})";
}

// A hint as (line, column, label)
using Hint = std::tuple<std::uint64_t, std::uint64_t, std::string>;
using Hints = std::vector<Hint>;

inline Hints all_hints(const Value& result) {
    EXPECT_EQ(result.kind(), Value::Kind::Array) << text_of(result);
    Hints hints;
    for (const Value& hint : result.elements()) {
        hints.emplace_back(natural_of(hint["position"]["line"]),
                           natural_of(hint["position"]["character"]), string_of(hint["label"]));
    }
    return hints;
}

// The values among the hints of an answer (`= 900m`)
inline Hints hints_of(const Value& result) {
    Hints values;
    for (Hint& hint : all_hints(result)) {
        if (std::get<2>(hint).rfind('=', 0) == 0) values.push_back(std::move(hint));
    }
    return values;
}

// The port names among the hints of an answer (`a:`)
inline Hints pins_of(const Value& result) {
    Hints pins;
    for (Hint& hint : all_hints(result)) {
        const std::string& label = std::get<2>(hint);
        if (!label.empty() && label.back() == ':') pins.push_back(std::move(hint));
    }
    return pins;
}

// The text of the hover of the request `id`, after the statement that
// defines the name
inline std::string values_of(const Answers& a, std::uint64_t id) {
    const std::string* text = a.result(id)["contents"]["value"].string();
    EXPECT_NE(text, nullptr) << "a hover";
    if (text == nullptr) return "";
    std::size_t after = text->rfind("---\n\n");
    return after == std::string::npos ? *text : text->substr(after + 5);
}

} // namespace lsp_test
