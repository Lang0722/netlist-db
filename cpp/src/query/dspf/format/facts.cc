#include "query/dspf/format/facts.h"

#include <algorithm>
#include <cstdio>

#include "query/dspf/format/edges.h"
#include "query/netkey.h"
#include "spice/text.h"
#include "text/chars.h"

namespace spice::query::dspf {

namespace {

using std::string;
using std::string_view;

// A file is a DSPF when one of its first lines starts with `*|DSPF`
constexpr std::size_t kDetectLines = 50;

bool starts_dspf(string_view line) {
    return starts_with_ignore_case(trim_start(line), "*|dspf");
}

// The key of `word` in `Words`: half of its hash, which is never the key
// that marks an empty slot of the map
std::uint64_t key_of(string_view word) { return hash_ignore_case(word) >> 1; }

// What the words of a `+` line are, for `Heads::words`
enum class PlusOf : std::uint8_t {
    Statement, // of a line that the parser reads: its words go in
    Parasitic, // of a parasitic line: not
};

} // namespace

void Words::add_line(string_view line) {
    auto splits = [](char c) {
        return c == '(' || c == ')' || c == '=' || c == '\'' || c == '"' || c == ',';
    };
    string_view piece;
    while (next_word(line, piece)) {
        std::size_t start = 0;
        for (std::size_t at = 0; at <= piece.size(); ++at) {
            if (at < piece.size() && !splits(piece[at])) continue;
            if (at > start) hashes_.insert(key_of(piece.substr(start, at - start)), 0);
            start = at + 1;
        }
    }
}

bool Words::may_hold(string_view word) const {
    std::uint32_t unused = 0;
    return hashes_.find(key_of(word), unused);
}

bool is_dspf_file(const string& path) {
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) return false;
    // the head of the file: its first lines, or 1 MiB (a netlist with
    // longer lines is no DSPF), read in steps so that a netlist costs a
    // small read
    string head;
    std::size_t step = std::size_t{64} << 10;
    for (;;) {
        const std::size_t at = head.size();
        head.resize(at + step);
        const std::size_t got = std::fread(&head[at], 1, step, file);
        head.resize(at + got);
        const auto lines = static_cast<std::size_t>(std::count(head.begin(), head.end(), '\n'));
        if (got == 0 || lines > kDetectLines || head.size() >= (std::size_t{1} << 20)) break;
        step *= 2;
    }
    const bool failed = std::ferror(file) != 0;
    std::fclose(file);
    if (failed) return false;
    // whole lines only, so that the decoding reads them as the parser does
    const std::size_t last = head.rfind('\n');
    if (last != string::npos) head.resize(last + 1);
    const string text = decode_text(std::move(head)).text;
    string_view rest = text;
    for (std::size_t k = 0; k < kDetectLines && !rest.empty(); ++k) {
        const std::size_t end = rest.find('\n');
        if (starts_dspf(rest.substr(0, end))) return true;
        if (end == string_view::npos) break;
        rest.remove_prefix(end + 1);
    }
    return false;
}

bool read_facts(const string& path, WantWords want, Heads& heads, string& error) {
    Lines lines;
    if (!lines.open(path, LineStart{}, Ahead::Thread, error)) return false;
    FileFacts& facts = heads.facts;
    std::vector<string> ports;
    BlockEdges edges;
    // the ports of the first definition go on on its `+` lines
    bool more_ports = false;
    // the words of a `+` line go with the statement before it
    PlusOf plus = PlusOf::Statement;
    Line line;
    while (lines.next(line)) {
        const Kind kind = kind_of(line.body);
        Record record;
        const Edge edge = edges.line(line.number, kind, record);
        if (edge == Edge::Start) heads.names.emplace_back(record.name);
        switch (kind.type) {
        case Kind::Type::Record:
            more_ports = false;
            if (record.type == Record::Type::Delimiter) facts.chars.delimiter = record.character;
            if (record.type == Record::Type::Divider) facts.chars.divider = record.character;
            break;
        case Kind::Type::Dot:
            more_ports = false;
            if (is_subckt(kind.word) && facts.subckt.empty()) {
                string_view words = kind.text;
                string_view word;
                next_word(words, word); // `.SUBCKT`
                if (next_word(words, word)) facts.subckt = string(word);
                more_ports = ports_in(words, ports);
            }
            plus = PlusOf::Statement;
            if (want == WantWords::Yes) heads.words.add_line(kind.text);
            break;
        case Kind::Type::Element: {
            more_ports = false;
            RcWords words;
            const bool parasitic =
                edge == Edge::Inside && kind.is_rc() && read_rc_words(kind.text, words);
            plus = parasitic ? PlusOf::Parasitic : PlusOf::Statement;
            if (!parasitic && want == WantWords::Yes) heads.words.add_line(kind.text);
            break;
        }
        case Kind::Type::Plus:
            if (more_ports) more_ports = ports_in(kind.text.substr(1), ports);
            if (plus == PlusOf::Statement && want == WantWords::Yes) {
                heads.words.add_line(line.body);
            }
            break;
        case Kind::Type::Blank:
        case Kind::Type::Comment:
        case Kind::Type::Dollar: break;
        }
    }
    if (!lines.error().empty()) {
        error = lines.error();
        return false;
    }
    for (const string& name : heads.names) facts.nets.add(name);
    for (const string& port : ports) facts.nets.add(port);
    for (string_view ground : kGroundNames) facts.nets.add(ground);
    heads.notes = lines.notes();
    return true;
}

} // namespace spice::query::dspf
