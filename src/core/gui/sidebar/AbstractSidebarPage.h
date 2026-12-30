/*
 * Xournal++
 *
 * Abstract Sidebar Page
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <vector>   // for vector

#include <gtk/gtk.h>  // for GtkToolItem

#include "model/DocumentListener.h"                    // for DocumentListener

class Control;

/// What the sidebar shows while a tab is open. Its button and its name are in SidebarTab
class AbstractSidebarPage: public DocumentListener {
public:
    AbstractSidebarPage(Control* control);
    ~AbstractSidebarPage() override;

public:
    virtual void enableSidebar() = 0;
    virtual void disableSidebar() = 0;

    virtual void layout() = 0;

    /// The whole sidebar was hidden or shown
    virtual void sidebarShownChanged() {}

    /// A setting which changes how the miniatures look has changed
    virtual void lookChanged() {}

    /**
     * If this sidebar page has data for the current document, e.g. if there are bookmarks or not
     */
    virtual bool hasData() = 0;

    /**
     * Gets the Widget to display
     */
    virtual GtkWidget* getWidget() = 0;

    /**
     * Temporary disable Sidebar (e.g. while saving)
     */
    virtual void setTmpDisabled(bool disabled);

    /**
     * A page was selected, supply additional to the Document Page the PDF Page
     */
    virtual void selectPageNr(size_t page, size_t pdfPage);

    /// The sorted 0-based indices of the document pages which the user has chosen in it, if it is on screen
    virtual std::vector<size_t> getSelectedPages() const;

    /**
     * Returns the Application controller
     */
    Control* getControl();

private:
protected:
    /**
     * The Control of the Application
     */
    Control* control = nullptr;
};
