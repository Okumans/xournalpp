/*
 * Xournal++
 *
 * The popover to set, change, open or remove a link
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>     // for size_t
#include <functional>  // for function
#include <memory>      // for unique_ptr
#include <optional>    // for optional
#include <vector>      // for vector

#include <gtk/gtk.h>  // for GtkWidget, GtkPopover

#include "model/LinkTarget.h"       // for LinkTargetPtr
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr

class Document;

namespace xoj {

/// The controls for one kind of target. A new kind of target gets its own form, and a line in the constructor of
/// LinkEditor.
class LinkTargetForm {
public:
    virtual ~LinkTargetForm() = default;

    virtual const char* getTitle() const = 0;
    virtual GtkWidget* getWidget() const = 0;
    /// What gets the keyboard focus
    virtual GtkWidget* getFocusWidget() const = 0;

    /// Starts over
    /// @param currentPage the number of the page the link is on (counted from 0)
    virtual void reset(const Document& doc, size_t currentPage) = 0;
    /// Shows a target of the kind of this form. Returns false for another kind.
    virtual bool show(const LinkTarget& target, const Document& doc) = 0;
    /// The target entered, nullptr if there is none (yet)
    virtual LinkTargetPtr getTarget(const Document& doc) const = 0;

    /// To be called when the user changes something, and when they press Enter
    std::function<void()> onChanged;
    std::function<void()> onActivate;
};

/// It knows nothing about what is linked: elements now, a part of a text later
class LinkEditor {
public:
    /// What the editor is opened for. Its functions are called at most once, after the popover has started to close.
    struct Request {
        /// Empty if the things to link have different links; nullptr if none of them has one
        std::optional<LinkTargetPtr> current;
        /// Says that they differ, for the case that `current` is empty. Translated.
        const char* mixedNote = "";
        size_t currentPage = 0;
        /// Sets the link, or removes it (nullptr)
        std::function<void(LinkTargetPtr)> apply;
        std::function<void(const LinkTarget&)> open;
    };

    /// @param parent the widget the popover points into
    LinkEditor(GtkWidget* parent, Document* doc, std::function<void()> focusParent);
    ~LinkEditor();
    LinkEditor(const LinkEditor&) = delete;
    LinkEditor& operator=(const LinkEditor&) = delete;

    /// @param pointingTo in coordinates of the parent
    void edit(const GdkRectangle& pointingTo, Request request);
    void close();

    GtkPopover* getPopover() const { return popover.get(); }

private:
    void selectForm(size_t index);
    void updateButtons();
    LinkTargetPtr getTarget();
    void applyTarget();

    Document* doc;
    std::function<void()> focusParent;
    Request request;

    xoj::util::GObjectSPtr<GtkPopover> popover;
    GtkStack* stack = nullptr;
    GtkWidget* mixedNote = nullptr;
    GtkWidget* removeButton = nullptr;
    GtkWidget* openButton = nullptr;
    GtkWidget* applyButton = nullptr;

    std::vector<std::unique_ptr<LinkTargetForm>> forms;
    std::vector<GtkToggleButton*> formButtons;
    size_t selectedForm = 0;
    /// The forms are being filled or read: what they report is not a change by the user
    bool loading = false;
};

}  // namespace xoj
