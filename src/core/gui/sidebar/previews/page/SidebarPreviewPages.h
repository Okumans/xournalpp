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
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <glib.h>
#include <gtk/gtk.h>

#include "gui/sidebar/previews/base/SidebarPreviewBase.h"
#include "gui/sidebar/previews/base/SidebarReorderDnd.h"
#include "gui/widgets/LazyFlowBox.h"

#include "SidebarPreviewPageEntry.h"  // for SidebarPreviewPageEntry

class Control;

class SidebarPreviewPages:
        public SidebarPreviewBase,
        private SidebarReorderDnd::Client,
        private xoj::widgets::LazyFlowBox::Client {
public:
    explicit SidebarPreviewPages(Control* control);
    ~SidebarPreviewPages() override;

public:
    void enableSidebar() override;
    void updatePreviews() override;
    void lookChanged() override;

    /// Sorted 0-based indices of the pages selected in the sidebar, if it is on screen.
    std::vector<size_t> getSelectedPages() const override;

    /// Called by card click / keyboard handlers.
    void onCardActivated(size_t index, bool ctrlHeld, bool shiftHeld);
    void clearMultiSelection();
    void selectAllPages();

    /// The most memory for the pictures of pages which are out of sight: some hundred of them, at twice the scale a
    /// quarter of that
    static constexpr size_t MAX_KEPT_BYTES = 32 << 20;
    size_t getKeptBytes() const;

public:
    // DocumentListener interface
    void pageSizeChanged(size_t page) override;
    void pageChanged(size_t page) override;
    void pageSelected(size_t page) override;
    void pageInserted(size_t number, const PageRef& page) override;
    void pageDeleted(size_t page) override;
    void pageMoved(size_t oldPos, size_t newPos) override;

private:
    size_t getEntryCount() const override;
    void forEachEntry(const std::function<void(SidebarPreviewBaseEntry&)>& visit) override;
    std::optional<graphene_rect_t> getEntryBounds(size_t index) override;
    bool areEntryBoundsFinal() const override;

    /// Enough of them for the number of pages
    void makeProbes();
    bool measureItemFrame() override;
    xoj::widgets::FlowLayout::Size getItemSize(size_t index) const override;
    GtkWidget* makeItem(size_t index) override;
    void dropItem(size_t index) override;
    void listLaidOut() override;
    std::optional<size_t> getItemToEnter() const override;
    /// Forgets the pictures which were not needed for the longest time, until the others fit into the memory for them
    void limitKeptMiniatures();
    /// Shows a card as its page is: number, current, selected, dragged
    void syncCard(size_t index);

    void attachCardControllers(SidebarPreviewPageEntry* entry);
    /// The only way to change the selection, but for emptying it with the list. It is two pages or more: below that,
    /// the current page is the selection.
    void setSelection(std::set<size_t> pages);
    void syncSelectionVisuals();
    /// Takes the current page, the selection and the anchor to their new numbers. `renumber` gives the new number of a
    /// page, or nothing if it is gone.
    void renumberPages(const std::function<std::optional<size_t>(size_t)>& renumber);
    /// The index a drop at (x, y) inserts before, and the line that shows it
    std::pair<size_t, SidebarReorderDnd::Line> findDropPosition(double x, double y) const;
    bool isNoOpDrop(const std::vector<size_t>& dragged, size_t insertBefore) const;
    /// Enables the page actions according to what is selected and shown
    void onMappingChanged();

    GdkContentProvider* prepareDrag(GtkWidget* item) override;
    void dragStarted(GtkWidget* item) override;
    GtkWidget* createDragIcon(GtkWidget* item) const override;
    void dragEnded() override;
    std::optional<SidebarReorderDnd::Line> getDropLine(const GValue* payload, double x, double y) const override;
    bool drop(const GValue* payload, double x, double y) override;


    struct Page {
        PageRef page;
        std::unique_ptr<SidebarPreviewPageEntry> card;  ///< Only in and near the visible part of the list
        /// Of the card which was here, for the next one. A job may still be drawing it
        std::shared_ptr<SidebarPreviewPicture> kept;
        uint64_t keptSince = 0;
    };
    /// The pages of the document in the order the sidebar has been told of
    std::vector<Page> pages;
    uint64_t keptCount = 0;

    /// What a card takes beside its miniature. Measured with cards which are never seen
    struct CardFrame {
        int width = 0;
        int height = 0;
        std::vector<int> minimumWidths;  ///< For numbers with one digit, two digits, ...: the least width of a card
        bool operator==(const CardFrame&) const = default;
    };
    CardFrame cardFrame;
    /// Cards with a large miniature, and with a tiny one and a number of one digit, two digits, ...
    std::vector<std::unique_ptr<SidebarPreviewPageEntry>> probes;

    std::unique_ptr<xoj::widgets::LazyFlowBox> list;
    GtkWidget* selectionRevealer = nullptr;
    GtkWidget* selectionLabel = nullptr;

    std::set<size_t> multiSelectedIndices;
    std::optional<size_t> anchorIndex;

    std::vector<size_t> activeDraggedIndices;

    std::array<gulong, 2> mappingSignalIds{};
    std::unique_ptr<SidebarReorderDnd> reorder;
};
