#include "TexRecolorUndoAction.h"

#include <algorithm>  // for any_of
#include <mutex>      // for unique_lock
#include <utility>    // for move

#include <glib.h>  // for g_warning

#include "control/Control.h"              // for Control
#include "control/stylebar/StyleBarController.h"  // for StyleBarController
#include "control/tools/EditSelection.h"  // for EditSelection
#include "gui/MainWindow.h"               // for MainWindow
#include "gui/XournalView.h"              // for XournalView
#include "model/Document.h"               // for Document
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

auto TexRecolorUndoAction::apply(Control* control, bool useAfter) -> bool {
    if (this->entries.empty()) {
        this->undone = !useAfter;
        return true;
    }

    auto applyEntry = [useAfter](Entry& entry) {
        if (!entry.element) {
            return;
        }
        const std::string& bytes = useAfter ? entry.newBytes : entry.oldBytes;
        TexImage probe;
        if (!probe.loadData(std::string(bytes))) {
            g_warning("TexRecolorUndoAction: failed to validate LaTeX render data; skipping entry");
            return;
        }
        if (!entry.element->loadData(std::string(bytes))) {
            g_warning("TexRecolorUndoAction: failed to load LaTeX render data; keeping existing color");
            return;
        }
        entry.element->setColor(useAfter ? entry.newColor : entry.oldColor);
        // Force bounds recomputation for the swapped render while holding the lock.
        (void)entry.element->getBoundingBox();
    };

    if (Document* doc = control ? control->getDocument() : nullptr) {
        std::unique_lock<Document> lock(*doc);
        for (Entry& entry: this->entries) {
            applyEntry(entry);
        }
    } else {
        for (Entry& entry: this->entries) {
            applyEntry(entry);
        }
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

    this->undone = !useAfter;
    return true;
}

auto TexRecolorUndoAction::undo(Control* control) -> bool { return apply(control, false); }

auto TexRecolorUndoAction::redo(Control* control) -> bool { return apply(control, true); }

auto TexRecolorUndoAction::getText() -> std::string { return _("Recolor LaTeX"); }
