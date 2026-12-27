#include "TexRecolorUndoAction.h"

#include <algorithm>  // for any_of
#include <utility>    // for move

#include <glib.h>  // for g_warning

#include "control/Control.h"              // for Control
#include "control/stylebar/StyleBarController.h"  // for StyleBarController
#include "control/tools/EditSelection.h"  // for EditSelection
#include "gui/MainWindow.h"               // for MainWindow
#include "gui/XournalView.h"              // for XournalView
#include "model/TexImage.h"               // for TexImage
#include "model/XojPage.h"                // for XojPage
#include "util/i18n.h"                    // for _

TexRecolorUndoAction::TexRecolorUndoAction(const PageRef& page, std::vector<Entry> entries):
        UndoAction("TexRecolorUndoAction"), entries(std::move(entries)) {
    this->page = page;
}

auto TexRecolorUndoAction::getPages() -> std::vector<PageRef> {
    if (this->page) {
        return {this->page};
    }
    return {};
}

auto TexRecolorUndoAction::apply(bool useAfter) -> bool {
    for (Entry& entry: this->entries) {
        if (!entry.element) {
            continue;
        }
        const std::string& bytes = useAfter ? entry.newBytes : entry.oldBytes;
        TexImage probe;
        if (!probe.loadData(std::string(bytes))) {
            g_warning("TexRecolorUndoAction: failed to validate LaTeX render data; skipping entry");
            continue;
        }
        if (!entry.element->loadData(std::string(bytes))) {
            g_warning("TexRecolorUndoAction: failed to load LaTeX render data; keeping existing color");
            continue;
        }
        entry.element->setColor(useAfter ? entry.newColor : entry.oldColor);
        // Force bounds recomputation for the swapped render while holding the lock.
        (void)entry.element->getBoundingBox();
    }
    return true;
}

auto TexRecolorUndoAction::takeBack(const DocumentWrite&) -> bool { return apply(false); }

auto TexRecolorUndoAction::repeat(const DocumentWrite&) -> bool { return apply(true); }

void TexRecolorUndoAction::tell(Control* control) {
    if (this->entries.empty()) {
        return;
    }

    if (this->page) {
        for (const Entry& entry: this->entries) {
            if (entry.element) {
                this->page->fireElementChanged(entry.element);
            }
        }
    }

    if (control) {
        if (MainWindow* win = control->getWindow()) {
            if (XournalView* xournal = win->getXournal()) {
                if (EditSelection* sel = xournal->getSelection()) {
                    const auto selView = sel->getElementsView();
                    const bool touchesSelection =
                            std::any_of(this->entries.begin(), this->entries.end(), [&selView](const Entry& entry) {
                                if (!entry.element) {
                                    return false;
                                }
                                for (const Element* e: selView) {
                                    if (e == entry.element) {
                                        return true;
                                    }
                                }
                                return false;
                            });
                    if (touchesSelection) {
                        sel->invalidateRenderBuffer();
                        xournal->repaintSelection();
                    }
                }
            }
        }
        control->getStyleBarController()->notifyChanged();
    }
}

auto TexRecolorUndoAction::getText() -> std::string { return _("Recolor LaTeX"); }
