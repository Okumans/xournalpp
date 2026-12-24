/*
 * Xournal++
 *
 * The tab of GTK's print dialog to pick the pages from their thumbnails
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "control/GtkUnixPrint.h"

#ifdef XOJ_HAS_GTK_UNIX_PRINT

#include <cstddef>  // for size_t

#include "gui/widgets/PagePicker.h"  // for PagePicker
#include "util/raii/GObjectSPtr.h"   // for GObjectSPtr

class Document;
class GladeSearchpath;
class Settings;

namespace xoj::popup {

/**
 * GtkPrintUnixDialog has its own "All Pages / Current Page / Pages" in the tab General, and does not tell when they
 * change. As only one tab is on screen at a time, it is enough to read them whenever this tab is shown, and to write
 * them whenever pages are picked in it. Both go through the GtkPrintSettings of the dialog.
 *
 * The dialog cannot be told to print no pages at all. While none is picked, its Print button is insensitive; if the
 * user leaves the tab like that, the choice made before is still there in General, and counts.
 */
class PrintPagesTab final {
public:
    /**
     * @param dialog Outlives the tab
     * @param initialSettings What the dialog has been set up with
     * @param currentPage 0-based
     */
    PrintPagesTab(GtkPrintUnixDialog* dialog, GtkPrintSettings* initialSettings, GladeSearchpath* gladeSearchPath,
                  Document* doc, Settings* settings, size_t pageCount, size_t currentPage);
    ~PrintPagesTab();
    PrintPagesTab(const PrintPagesTab&) = delete;
    PrintPagesTab& operator=(const PrintPagesTab&) = delete;

private:
    /// Shows what the dialog would print
    void readFromDialog();
    /// Makes the dialog print what has been picked
    void writeToDialog();
    void update();
    void updatePrintButton();

    GtkPrintUnixDialog* dialog;
    xoj::util::GObjectSPtr<GtkPrintSettings> initialSettings;
    size_t pageCount;
    size_t currentPage;
    GtkPageSet pageSet = GTK_PAGE_SET_ALL;
    bool shown = false;
    bool nothingToPrint = false;
    bool printBlocked = false;
    PagePicker picker;
    xoj::util::GObjectSPtr<GtkWidget> printButton;
    gulong buttonHandlerId = 0;
};

}  // namespace xoj::popup

#endif  // XOJ_HAS_GTK_UNIX_PRINT
