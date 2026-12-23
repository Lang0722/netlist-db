#include "dspf/format/lines.h"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <future>
#include <system_error>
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

// Whether the line ends with a `\` that may join the next one. White space
// can follow it, also of Unicode: every byte that is no printing ASCII is
// skipped. So it may say yes wrongly (also for a comment line), which only
// cuts the chunk earlier.
bool joins_next(string_view line) {
    while (!line.empty() && !(line.back() > ' ' && line.back() < '\x7f')) line.remove_suffix(1);
    return !line.empty() && line.back() == '\\';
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
    // `step`: the bytes of one read
    Chunker(std::FILE* file, std::size_t step) : file_(file), step_(step) {}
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
        chunk.notes.first_semicolon = decoded.semicolon.empty() ? 0 : decoded.semicolon.front();
        return true;
    }

  private:
    bool fill(string& error) {
        const std::size_t at = pending_.size();
        pending_.resize(at + step_);
        const std::size_t got = std::fread(&pending_[at], 1, step_, file_);
        pending_.resize(at + got);
        if (got == step_) return true;
        if (std::ferror(file_) != 0) {
            error = last_error();
            return false;
        }
        eof_ = true;
        return true;
    }

    std::FILE* file_;
    const std::size_t step_;
    string pending_; // the bytes read after the last chunk
    bool eof_ = false;
};

Lines::Lines() = default;
Lines::~Lines() = default;

bool Lines::open(const string& path, LineStart at, Ahead ahead, string& error) {
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        error = last_error();
        return false;
    }
    // No more than the file holds, and one byte to see its end: the bytes a
    // read is given are cleared first
    std::error_code no_size;
    const std::uint64_t size = std::filesystem::file_size(path, no_size);
    const bool small = !no_size && size < kChunk;
    chunker_ = std::make_unique<Chunker>(file, small ? static_cast<std::size_t>(size) + 1 : kChunk);
    if (at.offset > 0 && !seek_to(file, at.offset)) {
        error = last_error();
        return false;
    }
    if (ahead == Ahead::Thread) read_ahead();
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
    if (notes_.first_semicolon == 0 && chunk_.notes.first_semicolon != 0) {
        notes_.first_semicolon = before + chunk_.notes.first_semicolon;
    }
    pos_ = 0;
    return true;
}

void Lines::read_ahead() {
    ahead_ = std::async(std::launch::async,
                        [this] { return chunker_->next(ahead_chunk_, ahead_error_); });
}

bool Lines::read_chunk(Chunk& chunk) {
    if (!ahead_.valid()) return chunker_->next(chunk, error_);
    const bool got = ahead_.get();
    chunk = std::move(ahead_chunk_);
    error_ = ahead_error_;
    if (got) read_ahead();
    return got;
}

} // namespace spice::dspf
