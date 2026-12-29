#include "parse/prot.h"

#include "messages.h"
#include "scan/lines.h"
#include "scan/separators.h"
#include "scan/words.h"
#include "text/chars.h"
#include "text/encrypted.h"

namespace spice {

bool skip_encrypted_block(Cursor& c, Diagnostic& report) {
    Cursor at = c;
    Span word;
    if (!read_spaces(at) || !read_key(at, word)) return false;
    if (!names_encryption(text_at(c, word))) return false;
    at = line_end(at);
    // Stop at the line break before the next statement, which is parsed as usual
    const std::string_view rest = at.rest();
    const std::size_t next = rest.find_first_not_of(" \t\r\n");
    const std::size_t end = next == kNotFound ? rest.size() : rest.rfind('\n', next);
    report = messages::encrypted(text_at(c, word));
    report.pos = c.pos();
    at.skip_lines(end);
    c = at;
    return true;
}

} // namespace spice
