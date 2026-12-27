#include "WindowWork.h"

#include <algorithm>  // for find

#include "control/Control.h"              // for Control
#include "control/RememberedSelection.h"  // for RememberedSelection
#include "control/tools/EditSelection.h"  // for EditSelection
#include "control/tools/TextEditor.h"     // for TextEditor
#include "gui/MainWindow.h"               // for MainWindow
#include "gui/XournalView.h"              // for XournalView
#include "model/Layer.h"                  // for Layer
#include "model/XojPage.h"                // for XojPage

namespace xoj::edit {

static auto getXournal(Control& control) -> XournalView* {
    return control.getWindow() ? control.getWindow()->getXournal() : nullptr;
}

bool WindowWork::isGestureHoldingElements() const {
    const XournalView* xournal = getXournal(this->control);
    if (!xournal) {
        return false;
    }
    const EditSelection* selection = xournal->getSelection();
    return xournal->hasGestureHoldingElements() || (selection && selection->isMoving());
}

auto WindowWork::getOpenText() const -> std::optional<OpenText> {
    const TextEditor* editor = this->control.getTextEditor();
    if (!editor) {
        return std::nullopt;
    }
    const Layer* layer = editor->resolveOriginatingLayer();
    OpenText open{editor->getPage()->getId(), layer->getId()};
    if (const Element* opened = editor->getHiddenElement()) {
        // Only the thread which asks here deletes elements, but this one may be gone already
        for (const Element* e: layer->getElementsView()) {
            if (e == opened) {
                open.element = e->getElementId();
                break;
            }
        }
    }
    return open;
}

auto WindowWork::keepSelection(const std::vector<PageRef>& pages) -> std::function<void()> {
    XournalView* xournal = getXournal(this->control);
    const EditSelection* selection = xournal ? xournal->getSelection() : nullptr;
    if (!selection || std::find(pages.begin(), pages.end(), selection->getSourcePage()) == pages.end()) {
        return {};
    }
    RememberedSelection remembered(this->control);
    xournal->clearSelection();
    return [remembered = std::move(remembered)] { remembered.restore(); };
}

}  // namespace xoj::edit
