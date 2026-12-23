// The lines of a file read as a stream, in chunks of whole lines, each
// decoded as the parser decodes a file (`decode_text`): a line here is the
// line that the parser reads, with its number and byte offset in the file.
//
// A chunk is cut after a line end that ends no `\` join, at least 4 MiB in.
// No such cut within `kMaxChunk` is an error, so a chunk (and a line) is at
// most `kMaxChunk` plus 4 MiB and its offsets fit 32 bits. More than 2^32
// lines is an error.
//
// `Ahead::Thread` decodes the next chunk on a thread (a whole pass);
// `Ahead::No` reads on the caller's thread (one block, a few lines).
#pragma once

#include <cstddef>
#include <cstdint>
#include <future>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace spice::dspf {

constexpr std::size_t kMaxChunk = std::size_t{64} << 20;

// The start of a line; the default is the start of the file
struct LineStart {
    std::uint64_t offset = 0;
    std::uint32_t line = 1; // from 1
};

// One decoded line
struct Line {
    std::uint32_t number = 0; // in the file, from 1
    std::string_view body;    // without its line end (and the CR of a CR LF)
    std::string_view full;    // with its line end, as the parser's text holds it
    LineStart start;
};

// By line of the file; 0: none
struct DecodeNotes {
    std::uint32_t first_non_utf8 = 0;
    std::uint32_t first_lone_cr = 0;   // the first line that a lone CR ends
    std::uint32_t first_semicolon = 0; // the first line with a `;` comment
};

enum class Ahead : std::uint8_t { Thread, No };

class Lines {
  public:
    Lines();
    ~Lines();
    Lines(const Lines&) = delete;
    Lines& operator=(const Lines&) = delete;

    bool open(const std::string& path, LineStart at, Ahead ahead, std::string& error);

    // `line` stays valid until the next call. False at the end and on a
    // failed read (`error()` is then not empty).
    bool next(Line& line);
    const std::string& error() const { return error_; }

    // Of the lines read so far
    DecodeNotes notes() const { return notes_; }

  private:
    // Whole lines, decoded
    struct Chunk {
        std::string text;
        std::vector<std::uint32_t> starts; // of each line
        std::uint64_t bytes = 0;           // its size in the file
        DecodeNotes notes;                 // by line of the chunk (from 1)
    };
    class Chunker;

    bool next_chunk();
    bool read_chunk(Chunk& chunk);
    void read_ahead();

    std::unique_ptr<Chunker> chunker_;
    Chunk chunk_; // the current chunk
    std::size_t pos_ = 0;              // the next line in `chunk_`
    std::uint32_t line_ = 1;           // the number of the next line
    // Of the first line of `chunk_`
    std::uint64_t chunk_offset_ = 0;
    std::uint32_t chunk_line_ = 1;
    DecodeNotes notes_;
    bool done_ = false; // at the end, or the read failed
    std::string error_;
    // With `Ahead::Thread`: the read of the next chunk, on a thread
    Chunk ahead_chunk_;
    std::string ahead_error_;
    std::future<bool> ahead_; // the last member: its end waits for the thread
};

// After the last line end (a LF, or a CR that no LF follows) of a line that
// does not join the next one. False when there is none.
bool cut_point(std::string_view bytes, std::size_t& cut);

// A line ends at a LF, or at a CR that no LF follows.
void line_starts(std::string_view bytes, std::vector<std::uint32_t>& starts);

} // namespace spice::dspf
