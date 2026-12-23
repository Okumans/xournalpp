/*
 * Xournal++
 *
 * Dialog with export settings and live-synced visual page picker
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
#include <string>      // for string
#include <vector>      // for vector

#include <adwaita.h>
#include <gtk/gtk.h>  // for GtkWindow

#include "gui/Builder.h"
#include "gui/widgets/PagePicker.h"  // for PagePicker, PageChoice
#include "util/raii/GtkWindowUPtr.h"

class Document;
class GladeSearchpath;
class Settings;
struct ExportParameters;

namespace xoj::exporting {
class ExportFormat;
class ExportFormatRegistry;
}  // namespace xoj::exporting

namespace xoj::popup {
class ExportDialog {
public:
    ExportDialog(GladeSearchpath* gladeSearchPath, size_t currentPage, size_t pageCount, bool hasPdfBackground,
                 std::function<void(std::unique_ptr<ExportParameters>)> callbackFun, Document* doc = nullptr,
                 Settings* settings = nullptr, std::optional<std::vector<size_t>> initialSelectedPages = std::nullopt,
                 const xoj::exporting::ExportFormatRegistry* formats = nullptr);

public:
    inline GtkWindow* getWindow() const { return window.get(); }

private:
    static void selectQualityCriterion(GObject* dropDown, GParamSpec*, ExportDialog* self);
    static void onSuccessCallback(ExportDialog* self);

    const xoj::exporting::ExportFormat& selectedFormat();
    /// The formats that always export the whole document
    bool ignoresRanges();
    /// What the radio rows and the range entry say
    PageChoice readChoice();
    /// Makes the radio rows and the range entry say what has been chosen in the page picker
    void showChoice();
    /// Makes the page picker, the labels and the sensitivities follow the radio rows, the range entry and the format
    void updateRange();

private:
    size_t currentPage = 0;  ///< 1-based current page number
    size_t pageCount = 0;

    bool confirmed = false;
    bool hasPdfBackground = false;
    bool syncing = false;
    std::unique_ptr<ExportParameters> parameters;
    std::vector<std::string> pdfBackendIds;

    /// The formats offered, in the order of the format list
    const xoj::exporting::ExportFormatRegistry& formats;

    Builder builder;
    xoj::util::GtkWindowUPtr window;

    std::function<void(std::unique_ptr<ExportParameters>)> callbackFun;

    /// Its pane is in the window
    std::unique_ptr<PagePicker> picker;
};
};  // namespace xoj::popup
