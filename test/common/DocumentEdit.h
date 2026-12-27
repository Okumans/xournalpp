/*
 * Xournal++
 *
 * For tests which change a document directly
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <type_traits>

#include "control/Control.h"
#include "model/Document.h"
#include "model/DocumentWrite.h"
#include "model/Layer.h"
#include "model/XojPage.h"

namespace xoj::test {

/// For one change of this document: with the lock if it is the one of an application, whose workers may be drawing it
inline auto writeTo(const Document& doc) -> DocumentWrite {
    auto& changed = const_cast<Document&>(doc);
    return doc.isShared() ? DocumentWrite(changed) : DocumentWrite::unshared(changed);
}

/// Several changes of the document of an application under one lock. `change` gets the lock if it asks for it.
/// Control's own functions and the undo actions lock by themselves and are not to be called from `change`
template <class Change>
decltype(auto) editDocument(Control& control, Change&& change) {
    const DocumentWrite write(*control.getDocument());
    if constexpr (std::is_invocable_v<Change, const DocumentWrite&>) {
        return change(write);
    } else {
        return change();
    }
}

}  // namespace xoj::test
