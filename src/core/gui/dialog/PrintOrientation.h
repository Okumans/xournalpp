/*
 * Xournal++
 *
 * Keeps the paper orientation of GTK's print dialog in step with the pages to print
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
#include <vector>   // for vector

#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr

namespace xoj::popup {

/**
 * GtkPrintUnixDialog starts with portrait paper whatever the document looks like, and does not tell when the choice of
 * pages changes. It is enough to look at it whenever the orientation comes on screen, and before the job starts.
 *
 * The orientation follows the pages until the user picks another one in the dialog.
 */
class PrintOrientation final {
public:
    /**
     * Create it before the dialog gets its settings: these may select the printer.
     * @param pageIsLandscape For every page of the document
     * @param currentPage 0-based
     */
    PrintOrientation(GtkPrintUnixDialog* dialog, GtkPrintSettings* initialSettings, std::vector<bool> pageIsLandscape,
                     size_t currentPage);
    ~PrintOrientation();
    PrintOrientation(const PrintOrientation&) = delete;
    PrintOrientation& operator=(const PrintOrientation&) = delete;

    /// Applies the orientation of the pages now chosen in the dialog
    void update();

private:
    void follow(GtkPrintSettings* settings);

    GtkPrintUnixDialog* dialog;
    std::vector<bool> pageIsLandscape;
    size_t currentPage;
    GtkPageOrientation applied;                  ///< Another one in the dialog has been chosen by the user
    xoj::util::GObjectSPtr<GtkWidget> dropDown;  ///< Of the dialog. Null if GTK has renamed it.
};

}  // namespace xoj::popup

#endif  // XOJ_HAS_GTK_UNIX_PRINT
