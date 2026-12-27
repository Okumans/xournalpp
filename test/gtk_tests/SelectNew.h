/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>
#include <mutex>
#include <utility>

#include "control/Control.h"
#include "control/tools/EditSelection.h"
#include "model/Document.h"
#include "model/DocumentWrite.h"
#include "model/Layer.h"

namespace xoj::test {

/// Puts a new element on top of the layer, and makes a selection of it
inline auto selectNew(Control* control, const PageRef& page, Layer* layer, XojPageView* view, ElementPtr element)
        -> std::unique_ptr<EditSelection> {
    const Element* e = element.get();
    layer->addElement(DocumentWrite(*control->getDocument()), std::move(element));
    return SelectionFactory::createFromElementOnLayer(control, page, layer, view, e);
}

}  // namespace xoj::test
