#include "query/dspf/format/source.h"

#include <system_error>

#include "deck/paths.h"

namespace spice::query::dspf {

namespace fs = std::filesystem;

DspfNet held_net(const ReadBlock& block) {
    const BlockBuf& b = block.buf;
    const RcSums sums = block.sums();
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
    return changed ? "the file changed while the loader read it (its size or its modification "
                     "time)"
                   : message;
}

namespace {

// The stamp of `path`; else the error of the system.
bool read_stamp(const std::string& path, Stamp& stamp, std::error_code& failed) {
    stamp.size = fs::file_size(path, failed);
    if (failed) return false;
    stamp.modified = fs::last_write_time(path, failed);
    return !failed;
}

} // namespace

bool Stamp::of(const std::string& path, Stamp& stamp, std::string& error) {
    std::error_code failed;
    if (read_stamp(path, stamp, failed)) return true;
    error = system_error(failed.value());
    return false;
}

bool Stamp::check(const std::string& path, ReadError& error) const {
    Stamp now;
    std::error_code failed;
    if (read_stamp(path, now, failed)) {
        error.changed = now.size != size || now.modified != modified;
        return !error.changed;
    }
    error.changed = failed == std::errc::no_such_file_or_directory;
    error.message = system_error(failed.value());
    return false;
}

bool Source::lines_at(LineStart at, Ahead ahead, Lines& lines, ReadError& error) const {
    if (!stamp.check(path, error)) return false;
    return lines.open(path, at, ahead, error.message);
}

} // namespace spice::query::dspf
