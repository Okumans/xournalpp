/*
 * Xournal++
 *
 * Dialog to resize and rotate pages
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>       // for array
#include <cstddef>     // for size_t
#include <functional>  // for function
#include <memory>      // for unique_ptr
#include <optional>    // for optional
#include <vector>      // for vector

#include <adwaita.h>  // for AdwSpinRow
#include <gtk/gtk.h>  // for GtkWindow

#include "gui/Builder.h"                       // for Builder
#include "gui/widgets/PagePicker.h"            // for PagePicker, PageChoice
#include "gui/widgets/PageTransformPreview.h"  // for PageTransformPreview
#include "gui/widgets/PaperSizePane.h"         // for PaperSizePane
#include "model/PageOverview.h"                // for PageOverview
#include "model/PageTransform.h"               // for PageChange
#include "util/raii/GtkWindowUPtr.h"           // for GtkWindowUPtr

class Document;
class GladeSearchpath;
class Settings;

namespace xoj::popup {

class PageTransformDialog {
public:
    /**
     * @param currentPage 0-based
     * @param selectedPages 0-based. With several of them, the dialog starts out with them.
     * @param callback Called with the pages (0-based) once the dialog is closed
     */
    PageTransformDialog(GladeSearchpath* gladeSearchPath, Settings* settings, Document* doc, size_t currentPage,
                        std::vector<size_t> selectedPages,
                        std::function<void(const std::vector<size_t>&, const xoj::PageChange&)> callback);
    ~PageTransformDialog();

    inline GtkWindow* getWindow() const { return window.get(); }

private:
    enum class Scope { CURRENT, SELECTED, ALL, RANGE };

    void setUpContentRows();
    void setUpPageRows();
    void turn(int degreesCW);
    Scope getScope() const;
    void showPicker();

    /// The pages chosen. None if the range cannot be read.
    std::vector<size_t> getPages() const;
    xoj::PageChange getChange() const;
    /// Makes everything fit to the choices made
    void update();
    void updateSummary(size_t page, const xoj::PageChange& change);
    void updateNotes(const std::vector<size_t>& pages, const xoj::PageChange& change);

    GladeSearchpath* gladeSearchPath;
    Settings* settings;
    Document* doc;
    const std::vector<xoj::PageOverview> overview;
    const size_t currentPage;
    const std::vector<size_t> selectedPages;
    /// The one whose size the dialog starts out with
    const size_t referencePage;

    Builder builder;
    PaperSizePane pane;
    std::vector<Scope> scopes;  ///< The entries of the list
    std::array<GtkCheckButton*, 9> anchors{};
    bool updating = false;
    /// Whether pages of several sizes all get the chosen one. Without a decision of the user, that depends on whether a
    /// size was chosen or only a scale.
    std::optional<bool> sameSize;
    std::optional<std::pair<std::vector<size_t>, xoj::PageChange>> result;

    std::function<void(const std::vector<size_t>&, const xoj::PageChange&)> callback;
    xoj::util::GtkWindowUPtr window;
    std::unique_ptr<PagePicker> picker;  ///< Once it was needed
    PageTransformPreview preview;
};

}  // namespace xoj::popup
