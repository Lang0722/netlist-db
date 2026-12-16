// The sections of a `.lib` library file.
//
//     .lib tt          opens the section `tt`
//     ...              the text of the section
//     .endl tt         closes it
//
// A library file is searched once for each section loaded from it, and PDK
// model files are tens of MB with tens of sections. So the file is read
// once, the lines that open or close a section are found in one pass, and
// a search reads only those lines.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "text/decode.h"

namespace spice {

class LibFile {
  public:
    // `text`: the file as `decode_bytes` gives it (its `\` lines not
    // joined yet).
    explicit LibFile(DecodedText text);

    // The text of the section `section` (in lower case): from the end of
    // its name on the `.lib section` line, up to the next line that starts
    // with `.endl`. So the text starts with the rest of the `.lib` line,
    // and its first line is that line of the file. With several sections
    // of that name, the last one. The blank lines right before the `.endl`
    // line are not in it. `lines_before` is the number of lines of the
    // file before the `.lib` line. False when the file has no such
    // section.
    bool section(std::string_view section, std::string& body, std::uint32_t& lines_before) const;

    const DecodedText& text() const { return text_; }

  private:
    // A line that can open or close a section
    struct SectionLine {
        std::size_t start = 0;    // where the line starts in the text
        std::size_t end = 0;      // where it ends, after its line break
        std::uint32_t number = 0; // the number of the line, from 0
        bool opens = false;       // `.lib <name>`; else `.endl`
        std::size_t name = 0;     // when `opens`: where the name can start
    };

    DecodedText text_;
    std::vector<SectionLine> lines_;
};

// The text `body` of a section, with its `.lib <name>` lines blank: HSPICE
// reads on over such a line (the first `.endl` line ended the section), so
// the text of an inner section is a part of the outer one.
void blank_section_lines(std::string& body);

} // namespace spice
