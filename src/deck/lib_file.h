// The sections (`.lib tt` ... `.endl tt`) of a `.lib` library file. PDK model
// files are tens of MB with tens of sections, so the file is read once, and
// the lines that open or close a section are found in one pass, which makes
// the index of the sections by name: a call is a look-up, so a deck that
// calls each of many sections loads in linear time.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "text/decode.h"

namespace spice {

class LibFile {
  public:
    // As `decode_bytes` gives it: `\` lines not joined yet
    explicit LibFile(DecodedText text);

    // `section` in lower case. The section whose name, the first word after
    // `.lib`, is `section` in any letter case. From the end of its name on
    // the `.lib` line up to the next line that starts with `.endl`, without
    // the blank lines right before it; of several sections of that name, the
    // last.
    // `lines_before`: the file's lines before the `.lib` line. False when
    // there is no such section.
    bool section(std::string_view section, std::string& body, std::uint32_t& lines_before) const;

    // The names of the sections that the file defines, as written, in order,
    // each once (in any letter case): the `.lib <name>` lines outside a
    // section. A `.lib <file> <name>` line is a call.
    std::vector<std::string> defined_sections() const;

    const DecodedText& text() const { return text_; }

  private:
    // A line that can open or close a section
    struct SectionLine {
        std::size_t start = 0;    // where the line starts in the text
        std::size_t end = 0;      // where it ends, after its line break
        std::uint32_t number = 0; // the number of the line, from 0
        bool opens = false;       // `.lib <name> ...`; else `.endl`
        bool defines = false;     // when `opens`: no call, by the parser's rule
        std::size_t name = 0;     // when `opens`: where the name starts
        std::size_t name_len = 0; // and its length: 0 when there is none
        std::size_t text = 0;     // the text of the section, after its name
    };

    // Where the text of a section is, as `section` gives it
    struct Section {
        std::size_t start = 0;
        std::size_t end = 0;
        std::uint32_t lines_before = 0;
    };

    void index_sections();

    DecodedText text_;
    std::vector<SectionLine> lines_;
    std::unordered_map<std::string, Section> sections_; // by name in lower case
};

// Blanks the `.lib <name>` lines of a section: HSPICE reads on over them (the
// first `.endl` ends the section), so an inner section is part of the outer.
void blank_section_lines(std::string& body);

} // namespace spice
