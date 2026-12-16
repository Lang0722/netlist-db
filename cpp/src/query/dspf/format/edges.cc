#include "query/dspf/format/edges.h"

namespace spice::query::dspf {

Edge BlockEdges::line(std::uint32_t number, const Kind& kind, Record& record) {
    bool ends = false;
    switch (kind.type) {
    case Kind::Type::Record:
        record = record_of(kind.text);
        if (record.type == Record::Type::Net) {
            in_block_ = true;
            return Edge::Start;
        }
        break;
    case Kind::Type::Comment: ends = kind.section; break;
    case Kind::Type::Dot:
        if (is_subckt(kind.word)) {
            open_.push_back(number);
        } else if (is_ends(kind.word)) {
            if (!open_.empty()) open_.pop_back();
            ends = true;
        }
        break;
    case Kind::Type::Element: ends = !kind.is_rc(); break;
    case Kind::Type::Plus:
    case Kind::Type::Blank:
    case Kind::Type::Dollar: break;
    }
    if (!in_block_) return Edge::Outside;
    if (!ends) return Edge::Inside;
    in_block_ = false;
    return Edge::End;
}

} // namespace spice::query::dspf
