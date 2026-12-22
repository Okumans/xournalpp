/*
 * Xournal++
 *
 * Dialog to choose pages of a PDF file, and where to insert them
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
#include <string>      // for string
#include <vector>      // for vector

#include <gtk/gtk.h>  // for GtkWindow

#include "gui/Builder.h"                    // for Builder
#include "gui/widgets/PageThumbnailGrid.h"  // for PageThumbnailGrid
#include "util/raii/GtkWindowUPtr.h"        // for GtkWindowUPtr

#include "filesystem.h"  // for path

class GladeSearchpath;

namespace xoj::popup {

/// In the order of the drop down of the dialog
enum class PdfInsertPosition { AFTER_CURRENT, BEFORE_CURRENT, AT_END };

struct ImportPdfPagesSelection {
    fs::path pdfPath;
    std::vector<size_t> pages;  ///< 0-based, at least one
    PdfInsertPosition position = PdfInsertPosition::AFTER_CURRENT;
};

class ImportPdfPagesDialog {
public:
    /// @param callback Called if the user confirms
    ImportPdfPagesDialog(GladeSearchpath* gladeSearchPath, fs::path pdfPath,
                         std::function<void(const ImportPdfPagesSelection&)> callback);

    inline GtkWindow* getWindow() const { return window.get(); }

private:
    /// The range entry shows what is selected in the grid, or the other way round
    void updateEntry();
    void readEntry();
    void updateStatus(const std::string& error);
    void confirm();

    fs::path pdfPath;
    std::function<void(const ImportPdfPagesSelection&)> callback;

    Builder builder;
    xoj::util::GtkWindowUPtr window;
    bool updatingEntry = false;

    /// Refers to widgets of the window
    std::unique_ptr<PageThumbnailGrid> grid;
};

}  // namespace xoj::popup
