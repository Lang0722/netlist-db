// The lines of a file read as a stream: the bytes are read in chunks of
// whole lines and each chunk is decoded as the parser decodes a file
// (`decode_text`), so a line here is the line that the parser reads, with
// its number in the file and the byte offset where it starts.
//
// A chunk is cut after a line end (a LF, or a CR that no LF follows) that
// ends no `\` join, at least 4 MiB in when the lines allow it. Bytes with
// no such cut in `kMaxChunk` (a line that long, or a run of lines that `\`
// joins) are an error, not a chunk without bound; the end of the file is
// one chunk. So a chunk, and a line, is at most `kMaxChunk` plus 4 MiB,
// and the offsets in a chunk fit 32 bits. Line numbers are 32 bits too: a
// file of more lines is an error.
//
// `Ahead::Thread`: a thread reads and decodes the next chunk while the
// lines of one are read (a whole pass over a file). Memory: the chunk
// being read, one decoded ahead, the one being decoded and the bytes read
// after it. `Ahead::No`: the chunks are read on the thread of the caller
// (a read of one block, or of a few lines, where a thread would not pay).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace spice::query::dspf {

// The most bytes of a chunk before it is cut
constexpr std::size_t kMaxChunk = std::size_t{64} << 20;

// A place to start reading at: the byte offset of the start of a line,
// and its number (from 1). The default is the start of the file.
struct LineStart {
    std::uint64_t offset = 0;
    std::uint32_t line = 1;
};

// One decoded line
struct Line {
    std::uint32_t number = 0; // in the file, from 1
    std::string_view body;    // without its line end (and without the CR of a CR LF)
    std::string_view full;    // with its line end, as the text of the parser holds it
    LineStart start;          // where it starts in the file
};

// What the decoding found to report, by line of the file; 0: nothing
struct DecodeNotes {
    std::uint32_t first_non_utf8 = 0; // the first line with a byte that is not UTF-8
    std::uint32_t first_lone_cr = 0;  // the first line that a lone CR ends
};

// Whether the next chunk is read on a thread of its own
enum class Ahead : std::uint8_t { Thread, No };

// A file read line by line
class Lines {
  public:
    Lines();
    ~Lines();
    Lines(const Lines&) = delete;
    Lines& operator=(const Lines&) = delete;

    // Opens `path` to read it from `at`. False with the reason in `error`
    // when the file cannot be opened.
    bool open(const std::string& path, LineStart at, Ahead ahead, std::string& error);

    // Sets `line` to the next line, which stays valid until the next
    // call. False at the end of the file, and when the read failed: then
    // `error()` says why.
    bool next(Line& line);
    // Why the read failed; empty when it did not
    const std::string& error() const { return error_; }

    // The notes of the decoding of the lines read so far
    DecodeNotes notes() const { return notes_; }

  private:
    // One chunk of whole lines, decoded
    struct Chunk {
        std::string text;
        // The offset of the start of each of its lines in its bytes
        std::vector<std::uint32_t> starts;
        std::uint64_t bytes = 0; // its size in the file
        // What its decoding reported, by line of the chunk (from 1)
        DecodeNotes notes;
    };
    class Chunker;
    class Reader;

    bool next_chunk();
    bool read_chunk(Chunk& chunk);

    std::unique_ptr<Chunker> chunker_; // Ahead::No
    std::unique_ptr<Reader> reader_;   // Ahead::Thread
    Chunk chunk_;                      // the current chunk
    std::size_t pos_ = 0;              // the next line in it
    std::uint32_t line_ = 1;           // the number of the next line
    // The file offset and the line number of the first line of the
    // current chunk
    std::uint64_t chunk_offset_ = 0;
    std::uint32_t chunk_line_ = 1;
    DecodeNotes notes_;
    bool done_ = false; // the end of the file was read, or the read failed
    std::string error_;
};

// Where to cut `bytes` into a chunk of whole lines: after the last line
// end (a LF, or a CR that a byte other than LF follows) of a line that
// does not join the next one. False when there is no such place.
bool cut_point(std::string_view bytes, std::size_t& cut);

// Adds to `starts` the offset of the start of each line of `bytes`: a
// line ends at a LF, or at a CR that no LF follows.
void line_starts(std::string_view bytes, std::vector<std::uint32_t>& starts);

} // namespace spice::query::dspf
