/*
 * Xournal++
 *
 * Previews of the pages in the document (with multi-select & drag-to-reorder)
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <glib.h>
#include <gtk/gtk.h>

#include "gui/IconNameHelper.h"
#include "gui/sidebar/previews/base/SidebarPreviewBase.h"
#include "gui/sidebar/previews/base/SidebarReorderDnd.h"

class Control;
class SidebarPreviewPageEntry;

class SidebarPreviewPages: public SidebarPreviewBase, private SidebarReorderDnd::Client {
public:
    explicit SidebarPreviewPages(Control* control);
    ~SidebarPreviewPages() override;

public:
    void enableSidebar() override;
    std::string getName() override;
    std::string getIconName() override;
    void updatePreviews() override;

    /// Sorted 0-based indices of the pages selected in the sidebar, if it is on screen.
    std::vector<size_t> getSelectedPages() const;

    /// Called by card click / keyboard handlers.
    void onCardActivated(size_t index, bool ctrlHeld, bool shiftHeld);
    void clearMultiSelection();
    void selectAllPages();

public:
    // DocumentListener interface
    void pageSizeChanged(size_t page) override;
    void pageChanged(size_t page) override;
    void pageSelected(size_t page) override;
    void pageInserted(size_t number, const PageRef& page) override;
    void pageDeleted(size_t page) override;
    void pageMoved(size_t oldPos, size_t newPos) override;

private:
    void attachCardControllers(SidebarPreviewPageEntry* entry);
    /// The only way to change the selection, but for emptying it with the list. It is two pages or more: below that,
    /// the current page is the selection.
    void setSelection(std::set<size_t> pages);
    void syncSelectionVisuals();
    void updateIndices();
    /// Takes the current page, the selection and the anchor to their new numbers. `renumber` gives the new number of a
    /// page, or nothing if it is gone.
    void renumberPages(const std::function<std::optional<size_t>(size_t)>& renumber);
    /// No more columns than pages, so that the cards lie in the middle
    void limitColumns();
    /// The index a drop at (x, y) inserts before, and the line that shows it
    std::pair<size_t, SidebarReorderDnd::Line> findDropPosition(double x, double y) const;
    bool isNoOpDrop(const std::vector<size_t>& dragged, size_t insertBefore) const;
    /// The index of a card of the flow box
    size_t indexOf(GtkWidget* card) const;
    /// Enables the page actions according to what is selected and shown
    void onMappingChanged();

    GdkContentProvider* prepareDrag(GtkWidget* item) override;
    void dragStarted(GtkWidget* item) override;
    GtkWidget* createDragIcon(GtkWidget* item) const override;
    void dragEnded() override;
    std::optional<SidebarReorderDnd::Line> getDropLine(const GValue* payload, double x, double y) const override;
    bool drop(const GValue* payload, double x, double y) override;

    IconNameHelper iconNameHelper;

    GtkFlowBox* flowBox = nullptr;
    GtkWidget* selectionRevealer = nullptr;
    GtkWidget* selectionLabel = nullptr;

    std::set<size_t> multiSelectedIndices;
    std::optional<size_t> anchorIndex;

    std::vector<size_t> activeDraggedIndices;

    std::array<gulong, 2> mappingSignalIds{};
    std::unique_ptr<SidebarReorderDnd> reorder;
};
