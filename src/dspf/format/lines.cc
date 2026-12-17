#include "dspf/format/lines.h"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <thread>
#include <utility>

#include "deck/paths.h"
#include "spice/text.h"
#include "text/chars.h"

namespace spice::dspf {

namespace {

using std::string;
using std::string_view;

// The bytes read at a time
constexpr std::size_t kChunk = std::size_t{4} << 20;

// When `s` is one character of well-formed UTF-8
bool one_char(string_view s, char32_t& c) {
    auto byte = [&](std::size_t k) { return static_cast<unsigned char>(s[k]); };
    auto tail = [&](std::size_t k) { return (byte(k) & 0xC0) == 0x80; };
    const unsigned char lead = byte(0);
    if (lead < 0x80 && s.size() == 1) {
        c = lead;
        return true;
    }
    if ((lead & 0xE0) == 0xC0 && s.size() == 2 && tail(1)) {
        c = (char32_t{lead} & 0x1F) << 6 | (byte(1) & 0x3F);
        return c >= 0x80;
    }
    if ((lead & 0xF0) == 0xE0 && s.size() == 3 && tail(1) && tail(2)) {
        c = (char32_t{lead} & 0x0F) << 12 | (char32_t{byte(1)} & 0x3F) << 6 | (byte(2) & 0x3F);
        return c >= 0x800 && (c < 0xD800 || c > 0xDFFF);
    }
    if ((lead & 0xF8) == 0xF0 && s.size() == 4 && tail(1) && tail(2) && tail(3)) {
        c = (char32_t{lead} & 0x07) << 18 | (char32_t{byte(1)} & 0x3F) << 12 |
            (char32_t{byte(2)} & 0x3F) << 6 | (byte(3) & 0x3F);
        return c >= 0x10000 && c <= 0x10FFFF;
    }
    return false;
}

// Whether the line ends with a `\` that may join the next, trimming Unicode
// white space as the parser's join does. It does not check for a comment
// line, so it may say yes wrongly, which only cuts the chunk earlier.
bool joins_next(string_view line) {
    std::size_t end = line.size();
    while (end > 0) {
        // the last character: from the last byte of the last 4 that
        // starts one
        std::size_t from = end - 1;
        const std::size_t first = end >= 4 ? end - 4 : 0;
        while (from > first && (static_cast<unsigned char>(line[from]) & 0xC0) == 0x80) --from;
        char32_t c = 0;
        if (!one_char(line.substr(from, end - from), c)) return false;
        if (c == U'\\') return true;
        if (!is_whitespace(c) && c != 0xFEFF) return false;
        end = from;
    }
    return false;
}

// `offset` can be past 2 GiB
bool seek_to(std::FILE* file, std::uint64_t offset) {
#ifdef _WIN32
    return _fseeki64(file, static_cast<long long>(offset), SEEK_SET) == 0;
#else
    return fseeko(file, static_cast<off_t>(offset), SEEK_SET) == 0;
#endif
}

} // namespace

bool cut_point(string_view bytes, std::size_t& cut) {
    std::size_t end = bytes.size();
    while (end > 0) {
        const std::size_t at = bytes.find_last_of("\n\r", end - 1);
        if (at == string_view::npos) return false;
        end = at;
        string_view line = bytes.substr(0, at);
        if (bytes[at] == '\n') {
            if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        } else if (at + 1 >= bytes.size() || bytes[at + 1] == '\n') {
            // a CR at the end of the bytes read can be the CR of a CR LF
            continue;
        }
        if (!joins_next(line)) {
            cut = at + 1;
            return true;
        }
    }
    return false;
}

void line_starts(string_view bytes, std::vector<std::uint32_t>& starts) {
    starts.push_back(0);
    std::size_t k = 0;
    for (;;) {
        // searching a line at a time is far faster than a byte at a time
        const std::size_t lf = bytes.find('\n', k);
        const std::size_t cr = bytes.substr(k, lf == string_view::npos ? lf : lf - k).find('\r');
        const std::size_t end = cr == string_view::npos ? lf : k + cr;
        if (end == string_view::npos) return;
        k = end + 1;
        if (bytes[end] == '\r' && k < bytes.size() && bytes[k] == '\n') continue;
        if (k < bytes.size()) starts.push_back(static_cast<std::uint32_t>(k));
    }
}

// Reads a file in chunks of whole lines.
class Lines::Chunker {
  public:
    explicit Chunker(std::FILE* file) : file_(file), left_(bytes_left(file)) {}
    ~Chunker() { std::fclose(file_); }
    Chunker(const Chunker&) = delete;
    Chunker& operator=(const Chunker&) = delete;

    // False at the end of the file, and when the read failed (`error`)
    bool next(Chunk& chunk, string& error) {
        std::size_t cut = 0;
        for (;;) {
            if (pending_.size() >= kChunk && cut_point(pending_, cut)) break;
            if (eof_) {
                if (pending_.empty()) return false;
                cut = pending_.size();
                break;
            }
            if (pending_.size() >= kMaxChunk) {
                error = "no line ends in " + std::to_string(kMaxChunk >> 20) +
                        " MiB (a line that long, or a run of lines that `\\` joins): the file "
                        "is not read";
                return false;
            }
            if (!fill(error)) return false;
        }
        string rest = pending_.substr(cut);
        string bytes = std::move(pending_);
        bytes.resize(cut);
        pending_ = std::move(rest);
        chunk.starts.clear();
        line_starts(bytes, chunk.starts);
        chunk.bytes = bytes.size();
        DecodedText decoded = decode_text(std::move(bytes));
        chunk.text = std::move(decoded.text);
        chunk.notes.first_non_utf8 = decoded.first_non_utf8;
        chunk.notes.first_lone_cr = decoded.lone_cr.empty() ? 0 : decoded.lone_cr.front();
        return true;
    }

  private:
    bool fill(string& error) {
        // No more than the file holds, and one byte to see its end: the bytes
        // a read is given are cleared first.
        const std::size_t want = std::min(kChunk, left_ + 1);
        const std::size_t at = pending_.size();
        pending_.resize(at + want);
        const std::size_t got = std::fread(&pending_[at], 1, want, file_);
        pending_.resize(at + got);
        if (got == want) {
            // More than the file held when it was opened: it grew
            left_ = got > left_ ? kUnknownLeft : left_ - got;
            return true;
        }
        if (std::ferror(file_) != 0) {
            error = system_error(errno);
            return false;
        }
        eof_ = true;
        return true;
    }

    static constexpr std::size_t kUnknownLeft = SIZE_MAX - 1;

    // The bytes from the place of `file` to its end; kUnknownLeft when that is
    // not known (not a regular file)
    static std::size_t bytes_left(std::FILE* file) {
        const long at = std::ftell(file);
        if (at < 0 || std::fseek(file, 0, SEEK_END) != 0) return kUnknownLeft;
        const long end = std::ftell(file);
        if (std::fseek(file, at, SEEK_SET) != 0 || end < at) return kUnknownLeft;
        return static_cast<std::size_t>(end - at);
    }

    std::FILE* file_;
    std::size_t left_; // what the file holds after the bytes read, as far as known
    string pending_;   // the bytes read after the last chunk
    bool eof_ = false;
};

// Reads chunks ahead on a thread: one waits here while the next is read.
class Lines::Reader {
  public:
    explicit Reader(std::unique_ptr<Chunker> chunker)
        : chunker_(std::move(chunker)), thread_([this] { run(); }) {}

    ~Reader() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            closing_ = true;
        }
        changed_.notify_all();
        thread_.join();
    }

    // As `Chunker::next`
    bool next(Chunk& chunk, string& error) {
        std::unique_lock<std::mutex> lock(mutex_);
        changed_.wait(lock, [this] { return state_ != State::Empty; });
        if (state_ == State::Ended) {
            error = error_;
            return false;
        }
        std::swap(chunk, ready_);
        state_ = State::Empty;
        lock.unlock();
        changed_.notify_all();
        return true;
    }

  private:
    enum class State : std::uint8_t {
        Empty, // the thread reads the next chunk
        Full,  // `ready_` holds a chunk
        Ended, // the end of the file, or (`error_`) a read that failed
    };

    void run() {
        for (;;) {
            Chunk chunk;
            string error;
            const bool got = chunker_->next(chunk, error);
            std::unique_lock<std::mutex> lock(mutex_);
            changed_.wait(lock, [this] { return state_ == State::Empty || closing_; });
            if (closing_) return;
            if (got) {
                ready_ = std::move(chunk);
                state_ = State::Full;
            } else {
                error_ = std::move(error);
                state_ = State::Ended;
            }
            lock.unlock();
            changed_.notify_all();
            if (!got) return;
        }
    }

    std::unique_ptr<Chunker> chunker_;
    std::mutex mutex_;
    std::condition_variable changed_;
    State state_ = State::Empty;
    Chunk ready_;
    string error_;
    bool closing_ = false;
    std::thread thread_; // the last member: it starts once the others are made
};

Lines::Lines() = default;
Lines::~Lines() = default;

bool Lines::open(const string& path, LineStart at, Ahead ahead, string& error) {
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        error = system_error(errno);
        return false;
    }
    auto chunker = std::make_unique<Chunker>(file);
    if (at.offset > 0 && !seek_to(file, at.offset)) {
        error = system_error(errno);
        return false;
    }
    if (ahead == Ahead::Thread) {
        reader_ = std::make_unique<Reader>(std::move(chunker));
    } else {
        chunker_ = std::move(chunker);
    }
    line_ = at.line;
    chunk_offset_ = at.offset;
    chunk_line_ = at.line;
    return true;
}

bool Lines::next(Line& line) {
    if (pos_ >= chunk_.text.size() && !next_chunk()) return false;
    const string_view rest = string_view(chunk_.text).substr(pos_);
    const std::size_t lf = rest.find('\n');
    const std::size_t len = lf == string_view::npos ? rest.size() : lf + 1;
    line.full = rest.substr(0, len);
    line.body = line.full;
    if (!line.body.empty() && line.body.back() == '\n') line.body.remove_suffix(1);
    if (!line.body.empty() && line.body.back() == '\r') line.body.remove_suffix(1);
    line.number = line_;
    // The decoding keeps the line count (a lone CR is a LF, a `\` join
    // moves its line ends after the statement); else the next reads would
    // start at wrong offsets.
    const std::size_t k = line_ - chunk_line_;
    if (k >= chunk_.starts.size()) {
        error_ = "line " + std::to_string(line_) +
                 ": the decoded text of the file has more lines than its bytes";
        done_ = true;
        return false;
    }
    if (line_ == UINT32_MAX) {
        error_ = "the file has more than " + std::to_string(UINT32_MAX - 1) + " lines";
        done_ = true;
        return false;
    }
    line.start = LineStart{chunk_offset_ + chunk_.starts[k], line_};
    pos_ += len;
    ++line_;
    return true;
}

bool Lines::next_chunk() {
    if (done_) return false;
    const std::uint64_t read = chunk_.bytes;
    if (!read_chunk(chunk_)) {
        done_ = true;
        chunk_ = Chunk{};
        pos_ = 0;
        return false;
    }
    chunk_offset_ += read;
    chunk_line_ = line_;
    const std::uint32_t before = line_ - 1;
    if (notes_.first_non_utf8 == 0 && chunk_.notes.first_non_utf8 != 0) {
        notes_.first_non_utf8 = before + chunk_.notes.first_non_utf8;
    }
    if (notes_.first_lone_cr == 0 && chunk_.notes.first_lone_cr != 0) {
        notes_.first_lone_cr = before + chunk_.notes.first_lone_cr;
    }
    pos_ = 0;
    return true;
}

bool Lines::read_chunk(Chunk& chunk) {
    return reader_ ? reader_->next(chunk, error_) : chunker_->next(chunk, error_);
}

} // namespace spice::dspf
