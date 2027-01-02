// The include lines of a file, in the order of its text.
#pragma once

#include "spice/tree.h"

namespace spice {

// f(line) for each include line of `scope` and of the `.subckt` bodies in it.
// (Their depth is at most kMaxNesting)
template <class F>
void for_each_include(const Scope& scope, const F& f) {
    if (scope.includes.empty()) { // (a file can have millions of other lines)
        for (const Subckt& inner : scope.subckts) for_each_include(inner.body, f);
        return;
    }
    for (const Record& record : scope.order) {
        if (record.kind == RecordKind::Subckt) {
            for_each_include(scope.subckts[record.index].body, f);
        } else if (record.kind == RecordKind::Include) {
            f(scope.includes[record.index]);
        }
    }
}

} // namespace spice
