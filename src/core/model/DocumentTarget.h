/*
 * Xournal++
 *
 * A place in the document to which something leads
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <variant>  // for variant, monostate

#include "Ids.h"  // for ElementId, LayerId, PageId

/// It may be gone. std::monostate: there is none
using DocumentTarget = std::variant<std::monostate, PageId, LayerId, ElementId>;
