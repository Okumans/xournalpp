/*
 * Xournal++
 *
 * For GTK tests which change a document that is on screen.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <mutex>  // for lock_guard

#include "control/Control.h"
#include "model/Document.h"

namespace xoj::test {

/// Changes pages, layers or elements as the application does, with the document locked: the workers may be drawing
/// them. Control's own functions and the undo actions lock by themselves and are not to be called from `change`
template <class Change>
decltype(auto) editDocument(Control& control, Change&& change) {
    std::lock_guard lock(*control.getDocument());
    return change();
}

}  // namespace xoj::test
