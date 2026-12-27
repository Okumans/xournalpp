/*
 * Xournal++
 *
 * What the user is doing with the document in the window
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <optional>    // for optional
#include <vector>      // for vector

#include "model/Ids.h"      // for ElementId, LayerId, PageId
#include "model/PageRef.h"  // for PageRef

namespace xoj::edit {

/// DocumentEditor asks it, so that an edit takes nothing out of the hand of the user
class WorkInProgress {
public:
    virtual ~WorkInProgress() = default;

    /// A gesture has elements of the document, or is changing them. Until it ends, nobody else may edit
    virtual bool isGestureHoldingElements() const = 0;

    struct OpenText {
        PageId page = PageId::NONE;
        LayerId layer = LayerId::NONE;
        ElementId element = ElementId::NONE;  ///< NONE: the text is not on the layer yet
    };
    /// The text or the label which is open in the text editor
    virtual std::optional<OpenText> getOpenText() const = 0;

    /**
     * Elements on these pages are about to be replaced or removed. The selection lets go of its elements there now, or
     * it would end when the first of them goes.
     * @return selects those again which are still there, by their ids. To be called when all is done. May be empty
     */
    virtual std::function<void()> keepSelection(const std::vector<PageRef>& pages) = 0;
};

}  // namespace xoj::edit
