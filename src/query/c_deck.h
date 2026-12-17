// The deck of the C API (spice/query.h): a session.
#pragma once

#include <memory>

#include "query/session.h"
#include "spice/query.h"

struct spice_deck {
    std::unique_ptr<spice::query::Session> session;
};
