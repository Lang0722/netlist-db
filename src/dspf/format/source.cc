#include "dspf/format/source.h"

namespace spice::dspf {

DspfNet held_net(const BlockBuf& b) {
    const RcSums sums = b.sums();
    DspfNet net;
    net.name = b.name;
    net.has_total_cap = b.has_total_cap;
    net.total_cap = b.total_cap;
    net.r = sums.r;
    net.c = sums.c;
    net.pins = b.pins;
    net.index = b.index;
    net.at = b.start;
    net.unchecked = b.unchecked;
    net.records_past_limit = b.records_past_limit;
    return net;
}

std::string ReadError::text() const {
    return changed ? "the file changed while the loader read it" : message;
}

bool Source::check(ReadError& error) const {
    error.changed = stamp.changed(FileStamp::of(path)) == Changed::Yes;
    return !error.changed;
}

bool Source::lines_at(LineStart at, Ahead ahead, Lines& lines, ReadError& error) const {
    return check(error) && lines.open(path, at, ahead, error.message);
}

} // namespace spice::dspf
