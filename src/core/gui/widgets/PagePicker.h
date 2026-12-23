/*
 * Xournal++
 *
 * The pane to pick pages of the document from their thumbnails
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

#include <gtk/gtk.h>  // for GtkWidget

#include "gui/Builder.h"                    // for Builder
#include "gui/widgets/PageThumbnailGrid.h"  // for PageThumbnailGrid

class Document;
class GladeSearchpath;
class Settings;

namespace xoj::popup {

/// Which pages of a document to take: what "All pages", "Current page" and a range entry express together
struct PageChoice {
    enum class Scope { ALL, CURRENT, RANGE };

    Scope scope = Scope::ALL;
    /// As the user reads and types it, such as "1-3, 5". Only for Scope::RANGE.
    std::string range{};

    static PageChoice ofSelection(const std::vector<bool>& selection);
    /// @param pages 0-based. Those beyond pageCount are left out.
    static PageChoice ofPages(const std::vector<size_t>& pages, size_t pageCount);
};

/**
 * The thumbnails of all pages below a summary and the buttons All, None and Invert. The picker and the controls that
 * its dialog has for the same choice follow each other: the dialog calls setChoice() when its controls change, and
 * shows getChoice() when the picker calls back.
 */
class PagePicker {
public:
    /**
     * @param doc The thumbnails stay blank without a document
     * @param currentPage 0-based
     * @param picked Called whenever the user changes the choice in this pane, but not by setChoice()
     */
    PagePicker(GladeSearchpath* gladeSearchPath, Document* doc, Settings* settings, size_t pageCount,
               std::optional<size_t> currentPage, std::function<void()> picked);

    /// Owned by the picker until a container takes it
    GtkWidget* getWidget() const { return pane; }

    /// A range that cannot be read leaves the thumbnails as they are
    void setChoice(PageChoice choice);
    const PageChoice& getChoice() const { return choice; }
    /// Whether the choice can be read and has a page
    bool isValid() const;

    /// The pages whose thumbnails are selected
    const std::vector<bool>& getSelection() const { return grid->getSelection(); }
    size_t getSelectedCount() const { return grid->getSelectedCount(); }

    /// The text above the thumbnails
    void setSummary(const std::string& text);
    /// Scrolls to the first selected page, once there is a layout
    void scrollToSelection();
    /// Renders nothing any more. To call before the document goes away.
    void stop() { grid->stop(); }

private:
    void pick(PageChoice choice);

    Builder builder;
    GtkWidget* pane;
    std::optional<size_t> currentPage;
    std::function<void()> picked;
    PageChoice choice;
    bool readable = true;
    /// Refers to widgets of the builder
    std::unique_ptr<PageThumbnailGrid> grid;
};

}  // namespace xoj::popup
