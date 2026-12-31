/*
 * Xournal++
 *
 * GTK4 integration tests for the Pages and Layers sidebars: selection, drag-to-reorder and widget lifetime. The
 * controllers of the widgets are driven as GTK would drive them.
 *
 * @license GNU GPLv2 or later
 */

#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/PageBackgroundChangeController.h"
#include "control/ScrollHandler.h"
#include "control/actions/ActionDatabase.h"
#include "control/layer/LayerController.h"
#include "control/pages/PageController.h"
#include "enums/Action.enum.h"
#include "gui/sidebar/Sidebar.h"
#include "gui/sidebar/previews/base/SidebarReorderDnd.h"
#include "model/Document.h"
#include "model/DocumentWrite.h"
#include "model/Layer.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"

#include "SidebarGtkFixture.h"


namespace {
using namespace xoj::sidebar_test;

/// Presses on `item` and starts a drag. Returns what is dragged.
GdkContentProvider* beginDrag(const FoundController& source, GtkWidget* item) {
    const auto start =
            translate(item, source.widget, gtk_widget_get_width(item) / 2.0, gtk_widget_get_height(item) / 2.0);
    GdkContentProvider* content = nullptr;
    g_signal_emit_by_name(source.controller, "prepare", static_cast<double>(start.x), static_cast<double>(start.y),
                          &content);
    if (content) {
        g_signal_emit_by_name(source.controller, "drag-begin", static_cast<GdkDrag*>(nullptr));
    }
    return content;
}

/// Moves what is dragged to the point (x, y) of `area` and lets go. Returns whether something took the drop.
bool dropAt(GdkContentProvider* content, GtkWidget* area, double x, double y) {
    GtkWidget* picked = gtk_widget_pick(area, x, y, GTK_PICK_DEFAULT);
    const FoundController target = picked ? findController(picked, GTK_TYPE_DROP_TARGET) : FoundController{};
    if (!target) {
        return false;
    }
    gsize count = 0;
    const GType* types = gtk_drop_target_get_gtypes(GTK_DROP_TARGET(target.controller), &count);
    GValue value = G_VALUE_INIT;
    g_value_init(&value, types[0]);
    gboolean handled = false;
    if (gdk_content_provider_get_value(content, &value, nullptr)) {
        const auto at = translate(area, target.widget, x, y);
        GdkDragAction action{};
        g_signal_emit_by_name(target.controller, "motion", static_cast<double>(at.x), static_cast<double>(at.y),
                              &action);
        g_signal_emit_by_name(target.controller, "drop", &value, static_cast<double>(at.x), static_cast<double>(at.y),
                              &handled);
    }
    g_value_unset(&value);
    return handled;
}

/// A drag that is under way: the list can change before it is dropped
struct Drag {
    FoundController source;
    GdkContentProvider* content = nullptr;

    explicit Drag(GtkWidget* item): source(findController(item, GTK_TYPE_DRAG_SOURCE)) {
        if (source) {
            g_object_ref(source.controller);
            content = beginDrag(source, item);
        }
    }
    Drag(const Drag&) = delete;
    Drag& operator=(const Drag&) = delete;
    ~Drag() {
        if (content) {
            g_signal_emit_by_name(source.controller, "drag-end", static_cast<GdkDrag*>(nullptr), FALSE);
            g_object_unref(content);
        }
        if (source) {
            g_object_unref(source.controller);
        }
        runMainLoop();
    }
};

/// Emits the signals of a drag from `item` to the point (x, y) of `area`. Returns whether something took the drop.
bool dragAndDrop(GtkWidget* item, GtkWidget* area, double x, double y) {
    const Drag drag(item);
    return drag.content && dropAt(drag.content, area, x, y);
}

void rightClick(GtkWidget* widget) {
    const FoundController click = findController(widget, GTK_TYPE_GESTURE_CLICK, [](GtkEventController* c) {
        return gtk_gesture_single_get_button(GTK_GESTURE_SINGLE(c)) == GDK_BUTTON_SECONDARY;
    });
    ASSERT_TRUE(click);
    ASSERT_EQ(click.widget, widget);
    g_signal_emit_by_name(click.controller, "pressed", 1, 5.0, 5.0);
}

/// Records where the drop line was last asked for
struct RecordingClient: SidebarReorderDnd::Client {
    GdkContentProvider* prepareDrag(GtkWidget*) override { return gdk_content_provider_new_typed(G_TYPE_INT, 1); }
    void dragStarted(GtkWidget*) override {}
    GtkWidget* createDragIcon(GtkWidget*) const override { return nullptr; }
    void dragEnded() override {}
    std::optional<SidebarReorderDnd::Line> getDropLine(const GValue*, double, double y) const override {
        this->lineY = y;
        return std::nullopt;
    }
    bool drop(const GValue*, double, double) override { return false; }
    mutable double lineY = -1;
};

/// The pointer is held still while the list scrolls under it: the drop line has to follow the list
TEST(SidebarAutoScrollTest, dropLineIsRecomputedWhileTheListScrolls) {
    if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
        GTEST_SKIP() << "Requires a GTK display";
    }
    GtkWidget* window = gtk_window_new();
    gtk_window_set_default_size(GTK_WINDOW(window), 200, 300);
    GtkWidget* scroller = gtk_scrolled_window_new();
    gtk_window_set_child(GTK_WINDOW(window), scroller);
    GtkWidget* list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    for (int i = 0; i < 40; ++i) {
        GtkWidget* item = gtk_label_new("item");
        gtk_widget_set_size_request(item, -1, 40);
        gtk_box_append(GTK_BOX(list), item);
    }
    RecordingClient client;
    {
        const SidebarReorderDnd dnd(GTK_SCROLLED_WINDOW(scroller), list, G_TYPE_INT, client);
        gtk_window_present(GTK_WINDOW(window));
        runMainLoop();

        const Drag drag(gtk_widget_get_first_child(list));
        ASSERT_TRUE(drag.content);
        const FoundController target = findController(gtk_widget_get_parent(list), GTK_TYPE_DROP_TARGET);
        ASSERT_TRUE(target);
        const double held = gtk_widget_get_height(scroller) - 4;  // nothing is scrolled yet
        GdkDragAction action{};
        g_signal_emit_by_name(target.controller, "motion", 20.0, held, &action);
        ASSERT_EQ(client.lineY, held);
        waitFor([scroller] {
            return gtk_adjustment_get_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroller))) > 0;
        });

        const double scrolled =
                gtk_adjustment_get_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroller)));
        ASSERT_GT(scrolled, 0);
        EXPECT_NEAR(client.lineY, held + scrolled, 0.01);
        g_signal_emit_by_name(target.controller, "leave");
    }
    gtk_window_destroy(GTK_WINDOW(window));
    runMainLoop(30);
}

/// Shows a drop line across the list at the pointer
struct LineClient: RecordingClient {
    std::optional<SidebarReorderDnd::Line> getDropLine(const GValue*, double, double y) const override {
        return SidebarReorderDnd::Line{10, y, 90, y};
    }
};

/// Cairo takes no picture higher than 32767 pixels, and GTK 4.14 ends the program if one is asked for
TEST(SidebarDropLineTest, theWidgetOfTheLineDoesNotGrowWithTheList) {
    if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
        GTEST_SKIP() << "Requires a GTK display";
    }
    GtkWidget* window = gtk_window_new();
    gtk_window_set_default_size(GTK_WINDOW(window), 200, 300);
    GtkWidget* scroller = gtk_scrolled_window_new();
    gtk_window_set_child(GTK_WINDOW(window), scroller);
    GtkWidget* list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget* item = gtk_label_new("item");
    gtk_widget_set_size_request(item, -1, 100000);
    gtk_box_append(GTK_BOX(list), item);
    LineClient client;
    {
        const SidebarReorderDnd dnd(GTK_SCROLLED_WINDOW(scroller), list, G_TYPE_INT, client);
        GtkWidget* line = gtk_widget_get_next_sibling(list);
        gtk_window_present(GTK_WINDOW(window));
        runMainLoop();
        EXPECT_FALSE(gtk_widget_get_mapped(line));

        const Drag drag(item);
        const FoundController target = findController(gtk_widget_get_parent(list), GTK_TYPE_DROP_TARGET);
        ASSERT_TRUE(target);
        for (const double y: {150.0, 200.0}) {
            GdkDragAction action{};
            g_signal_emit_by_name(target.controller, "motion", 20.0, y, &action);
            runMainLoop(30);
            EXPECT_TRUE(gtk_widget_get_mapped(line));
            const auto bounds = boundsIn(line, gtk_widget_get_parent(list));
            EXPECT_LE(bounds.origin.x, 7.5F);
            EXPECT_GE(bounds.origin.x + bounds.size.width, 92.5F);
            EXPECT_LE(bounds.origin.y, static_cast<float>(y) - 2.5F);
            EXPECT_GE(bounds.origin.y + bounds.size.height, static_cast<float>(y) + 2.5F);
            EXPECT_LE(bounds.size.height, 20);
        }
        g_signal_emit_by_name(target.controller, "leave");
        runMainLoop(30);
        EXPECT_FALSE(gtk_widget_get_mapped(line));
    }
    gtk_window_destroy(GTK_WINDOW(window));
    runMainLoop(30);
}

class SidebarReorderGtkTest: public SidebarGtkFixture {
protected:
    void ctrlSpace(int page) { pressKey(card(page), GDK_KEY_space, GDK_CONTROL_MASK); }
    std::vector<size_t> selected() const { return sidebar()->getSelectedPages(); }
    bool deleteEnabled() const { return control->getActionDatabase()->isActionEnabled(Action::DELETE_PAGE); }

    /// The cards that carry the style class
    std::vector<size_t> marked(const char* cssClass) const {
        std::vector<size_t> res;
        for (size_t i = 0; i < control->getDocument()->getPageCount(); ++i) {
            if (gtk_widget_has_css_class(cardBox(card(static_cast<int>(i))), cssClass)) {
                res.push_back(i);
            }
        }
        return res;
    }

    /// The sidebar marks the page the canvas has as current, and what it shows as selected is what the actions take
    void expectConsistent() const {
        const size_t current = control->getCurrentPageNo();
        EXPECT_EQ(marked("is-current"), std::vector<size_t>{current}) << "current page marker";
        const auto checked = marked("is-selected");
        EXPECT_NE(checked.size(), 1U);
        EXPECT_EQ(control->getPageController().selectedPages(),
                  checked.empty() ? std::vector<size_t>{current} : checked);
    }

    /// Pages low enough for the canvas to show all of them, with the second one current
    void makeVisiblePages(size_t count) {
        makePages(count);
        for (size_t i = 0; i < count; ++i) {
            edit([&](const DocumentWrite& write) { control->getDocument()->getPage(i)->setSize(write, 600, 100); });
            control->firePageSizeChanged(i);
        }
        control->getScrollHandler()->jumpToPage(1);
        control->firePageSelected(size_t{1});
        runMainLoop();
    }
};

/// Five cards of 100x100 in two columns, 10 apart: 0 1 / 2 3 / 4
std::vector<graphene_rect_t> gridOfFive() {
    std::vector<graphene_rect_t> rects;
    for (int i = 0; i < 5; ++i) {
        rects.push_back(GRAPHENE_RECT_INIT(static_cast<float>(10 + 110 * (i % 2)),
                                           static_cast<float>(10 + 110 * (i / 2)), 100, 100));
    }
    return rects;
}

/// Before the first card of a row is also after the last card of the row above: the line goes where the pointer is
TEST(SidebarDropLineTest, lineIsDrawnInTheRowOfThePointer) {
    const auto [before, line] = SidebarReorderDnd::findGridPosition(gridOfFive(), 20, 170);
    EXPECT_EQ(before, 2U);
    EXPECT_LT(line.x1, 10);
    EXPECT_EQ(line.x1, line.x2);
    EXPECT_EQ(line.y1, 120);
    EXPECT_EQ(line.y2, 220);

    const auto [after, lineAfter] = SidebarReorderDnd::findGridPosition(gridOfFive(), 210, 60);
    EXPECT_EQ(after, 2U);
    EXPECT_GT(lineAfter.x1, 220);
    EXPECT_EQ(lineAfter.y1, 10);
}

TEST(SidebarDropLineTest, aCardAloneInTheLastRowIsStillPartOfTheGrid) {
    const auto [before, line] = SidebarReorderDnd::findGridPosition(gridOfFive(), 20, 320);
    EXPECT_EQ(before, 4U);
    EXPECT_EQ(line.x1, line.x2);
    // The empty place next to it
    const auto [end, lineEnd] = SidebarReorderDnd::findGridPosition(gridOfFive(), 180, 235);
    EXPECT_EQ(end, 5U);
    EXPECT_GT(lineEnd.x1, 110);
    EXPECT_LT(lineEnd.x1, 120);
}

/// GTK keeps the drag source of a drag alive: its handlers run after the rows are gone
TEST_F(SidebarReorderGtkTest, layerDragEndsAfterTheRowsWereRebuilt) {
    makeLayers("ABC");
    const PoisonFreedMemory poison;
    const FoundController source = findController(row(0), GTK_TYPE_DRAG_SOURCE);
    ASSERT_TRUE(source);
    g_object_ref(source.controller);
    GdkContentProvider* content = beginDrag(source, row(0));
    ASSERT_TRUE(content);

    layers()->deleteCurrentLayer();
    layers()->deleteCurrentLayer();
    runMainLoop();

    g_signal_emit_by_name(source.controller, "drag-end", static_cast<GdkDrag*>(nullptr), FALSE);
    g_object_unref(source.controller);
    g_object_unref(content);
    EXPECT_EQ(layerOrder(), "A");
}

TEST_F(SidebarReorderGtkTest, pageDragEndsAfterThePageWasDeleted) {
    makePages(3);
    const PoisonFreedMemory poison;
    const FoundController source = findController(card(0), GTK_TYPE_DRAG_SOURCE);
    ASSERT_TRUE(source);
    g_object_ref(source.controller);
    GdkContentProvider* content = beginDrag(source, card(0));
    ASSERT_TRUE(content);

    control->getPageController().deletePages(control->getPageController().selectedPages());
    runMainLoop();

    g_signal_emit_by_name(source.controller, "drag-end", static_cast<GdkDrag*>(nullptr), FALSE);
    g_object_unref(source.controller);
    g_object_unref(content);
    EXPECT_EQ(control->getDocument()->getPageCount(), 2U);
}

TEST_F(SidebarReorderGtkTest, pageDroppedBelowTheLastOneGoesToTheEnd) {
    makePages(2);
    const auto before = pages();
    GtkWidget* scroller = scrollerOf(flowBox());
    const auto last = boundsIn(card(1), scroller);
    const double y = gtk_widget_get_height(scroller) - 4;
    ASSERT_GT(y, last.origin.y + last.size.height + 20) << "no empty space below the last page";

    // Left of the centre of the card: "after" must not depend on x
    EXPECT_TRUE(dragAndDrop(card(0), scroller, last.origin.x + 4, y));
    EXPECT_EQ(pages(), (std::vector<PageRef>{before[1], before[0]}));
}

/// A page drag names indices: once the list changed they name other pages
TEST_F(SidebarReorderGtkTest, pageDragDoesNothingOnceThePagesWereRenumbered) {
    makePages(4);
    GtkWidget* scroller = scrollerOf(flowBox());
    const std::vector<std::pair<const char*, std::function<void()>>> changes = {
            {"page inserted", [this] { control->getPageBackgroundChangeController()->insertNewPage(0, false); }},
            {"page deleted",
             [this] { control->getPageController().deletePages(control->getPageController().selectedPages()); }},
            {"page moved", [this] { control->getPageController().movePages({3}, 0); }},
            {"list rebuilt", [this] { control->fireDocumentChanged(DOCUMENT_CHANGE_COMPLETE); }},
    };
    for (const auto& [name, change]: changes) {
        SCOPED_TRACE(name);
        const Drag drag(card(1));
        ASSERT_TRUE(drag.content);
        change();
        runMainLoop();
        const auto before = pages();
        const auto first = boundsIn(card(0), scroller);
        EXPECT_FALSE(dropAt(drag.content, scroller, first.origin.x + 4, first.origin.y + 4));
        EXPECT_EQ(pages(), before);
    }
    // The next drag works again
    const auto before = pages();
    const auto first = boundsIn(card(0), scroller);
    EXPECT_TRUE(dragAndDrop(card(1), scroller, first.origin.x + 4, first.origin.y + 4));
    EXPECT_EQ(pages().front(), before[1]);
}

/// The dragged pages are dimmed. A drag goes on while the pages change
TEST_F(SidebarReorderGtkTest, theDraggedPagesStayDimmedWhereverTheyGo) {
    using Cards = std::vector<size_t>;
    makeVisiblePages(5);
    const auto insertAtTheFront = [this] {
        control->getPageBackgroundChangeController()->insertNewPage(0, false);
        runMainLoop();
    };
    {
        const Drag drag(card(1));
        ASSERT_TRUE(drag.content);
        ASSERT_EQ(marked("dnd-dragging"), Cards{1});
        insertAtTheFront();
        EXPECT_EQ(marked("dnd-dragging"), Cards{2});
        control->getPageController().movePages({5}, 0);
        runMainLoop();
        EXPECT_EQ(marked("dnd-dragging"), Cards{3});
        control->getPageController().deletePages({0});
        runMainLoop();
        EXPECT_EQ(marked("dnd-dragging"), Cards{2});
        control->getPageController().deletePages({2});
        runMainLoop();
        EXPECT_EQ(marked("dnd-dragging"), Cards{}) << "the dragged page is gone";
    }
    ASSERT_EQ(control->getDocument()->getPageCount(), 4U);
    control->getScrollHandler()->jumpToPage(1);
    control->firePageSelected(size_t{1});
    runMainLoop();
    ctrlSpace(3);  // Beside the current page
    ASSERT_EQ(selected(), (Cards{1, 3}));
    {
        const Drag drag(card(1));
        ASSERT_TRUE(drag.content);
        ASSERT_EQ(marked("dnd-dragging"), (Cards{1, 3}));
        control->getPageController().movePages({3}, 0);
        runMainLoop();
        EXPECT_EQ(marked("dnd-dragging"), (Cards{0, 2})) << "the last one went before the other";
        insertAtTheFront();
        EXPECT_EQ(marked("dnd-dragging"), (Cards{1, 3}));
    }
    EXPECT_EQ(marked("dnd-dragging"), Cards{}) << "after the drag";
    {
        const Drag drag(card(1));
        ASSERT_TRUE(drag.content);
        control->fireDocumentChanged(DOCUMENT_CHANGE_COMPLETE);
        runMainLoop();
        EXPECT_EQ(marked("dnd-dragging"), Cards{}) << "another document";
    }
}

/// A layer drag names a layer number of one page
TEST_F(SidebarReorderGtkTest, layerDragDoesNothingOnceTheLayersChanged) {
    makePages(2);
    makeLayers("ABC");
    control->getScrollHandler()->jumpToPage(1);
    control->firePageSelected(size_t{1});
    makeLayers("DEF");
    control->getScrollHandler()->jumpToPage(0);
    control->firePageSelected(size_t{0});
    runMainLoop();

    GtkWidget* scroller = scrollerOf(listBox());
    auto dropOnTop = [&](const Drag& drag) {
        return dropAt(drag.content, scroller, gtk_widget_get_width(scroller) / 2.0,
                      boundsIn(row(0), scroller).origin.y + 2);
    };
    {
        const Drag drag(row(2));  // A
        ASSERT_TRUE(drag.content);
        control->getScrollHandler()->jumpToPage(1);
        control->firePageSelected(size_t{1});
        runMainLoop();
        ASSERT_EQ(layerOrder(), "DEF");
        EXPECT_FALSE(dropOnTop(drag));
        EXPECT_EQ(layerOrder(), "DEF");
    }
    {
        const Drag drag(row(2));  // D
        ASSERT_TRUE(drag.content);
        layers()->deleteCurrentLayer();
        runMainLoop();
        ASSERT_EQ(layerOrder(), "DE");
        EXPECT_FALSE(dropOnTop(drag));
        EXPECT_EQ(layerOrder(), "DE");
    }
    EXPECT_TRUE(dragAndDrop(row(1), scroller, gtk_widget_get_width(scroller) / 2.0,
                            boundsIn(row(0), scroller).origin.y + 2));
    EXPECT_EQ(layerOrder(), "ED");
}

TEST_F(SidebarReorderGtkTest, layerDroppedToTopMiddleAndBottom) {
    makeLayers("ABC");  // Rows, from the top: C B A
    GtkWidget* scroller = scrollerOf(listBox());
    const double x = gtk_widget_get_width(scroller) / 2.0;
    auto top = [&](int i) { return boundsIn(row(i), scroller).origin.y; };

    EXPECT_TRUE(dragAndDrop(row(2), scroller, x, top(0) + 2));
    EXPECT_EQ(layerOrder(), "BCA");

    EXPECT_TRUE(dragAndDrop(row(0), scroller, x, top(1) + boundsIn(row(1), scroller).size.height - 2));
    EXPECT_EQ(layerOrder(), "BAC");  // Rows: C A B

    const double below = gtk_widget_get_height(scroller) - 4;
    ASSERT_GT(below, top(2) + boundsIn(row(2), scroller).size.height + 20);
    EXPECT_TRUE(dragAndDrop(row(0), scroller, x, below));
    EXPECT_EQ(layerOrder(), "CBA");
}

TEST_F(SidebarReorderGtkTest, backgroundRowCannotBeDraggedAndKeepsTheActiveLayer) {
    makeLayers("ABC");
    layers()->switchToLay(layers()->getCurrentPage(), 2);
    GtkWidget* background = shown("layerBackgroundRow");
    EXPECT_FALSE(findController(background, GTK_TYPE_DRAG_SOURCE));
    EXPECT_FALSE(findController(background, GTK_TYPE_DROP_TARGET, [](GtkEventController* c) {
        const GType* types = gtk_drop_target_get_gtypes(GTK_DROP_TARGET(c), nullptr);
        return types && g_strcmp0(g_type_name(types[0]), "XoppLayerDragPayload") == 0;
    }));

    rightClick(background);
    EXPECT_EQ(layers()->getCurrentLayerId(), 2U);
    ASSERT_TRUE(gtk_widget_activate_action(background, "bg.toggle-visible", nullptr));
    EXPECT_FALSE(layers()->getCurrentPage()->isLayerVisible(0));
    EXPECT_EQ(layers()->getCurrentLayerId(), 2U);
}

TEST_F(SidebarReorderGtkTest, ctrlAndShiftSelectPages) {
    makePages(5);
    ctrlSpace(2);
    EXPECT_EQ(selected(), (std::vector<size_t>{0, 2}));
    ctrlSpace(2);
    EXPECT_TRUE(selected().empty());
    ctrlSpace(1);
    pressKey(card(3), GDK_KEY_space, GDK_SHIFT_MASK);
    EXPECT_EQ(selected(), (std::vector<size_t>{1, 2, 3}));
    EXPECT_EQ(control->getCurrentPageNo(), 0U);
}

TEST_F(SidebarReorderGtkTest, shiftRangeStartsAtThePickedPageWhereverItWent) {
    makePages(5);
    ctrlSpace(1);
    pressKey(card(0), GDK_KEY_space);  // The first page is picked alone
    control->getPageController().movePages({0}, 3);
    runMainLoop();
    pressKey(card(3), GDK_KEY_space, GDK_SHIFT_MASK);
    EXPECT_EQ(selected(), (std::vector<size_t>{2, 3}));

    pressKey(card(2), GDK_KEY_space);
    control->getPageBackgroundChangeController()->insertNewPage(0, false);  // The picked page is the fourth now
    runMainLoop();
    pressKey(card(5), GDK_KEY_space, GDK_SHIFT_MASK);
    EXPECT_EQ(selected(), (std::vector<size_t>{3, 4, 5})) << "after an insertion before it";
}

TEST_F(SidebarReorderGtkTest, shiftRangeStartsAtTheCurrentPageOnceThePickedOneIsDeleted) {
    makePages(5);
    pressKey(card(1), GDK_KEY_space);
    control->getPageController().deletePages(control->getPageController().selectedPages());
    runMainLoop();
    control->firePageSelected(size_t{2});
    pressKey(card(3), GDK_KEY_space, GDK_SHIFT_MASK);
    EXPECT_EQ(selected(), (std::vector<size_t>{2, 3}));
}

TEST_F(SidebarReorderGtkTest, rightClickKeepsTheSelectionOnlyInsideIt) {
    makePages(4);
    ctrlSpace(2);
    rightClick(card(2));
    EXPECT_EQ(selected(), (std::vector<size_t>{0, 2}));
    rightClick(card(3));
    EXPECT_TRUE(selected().empty());
    EXPECT_EQ(control->getCurrentPageNo(), 3U);
}

TEST_F(SidebarReorderGtkTest, movingTheSelectedPagesKeepsThemSelected) {
    makePages(5);
    ctrlSpace(1);
    ctrlSpace(2);
    ctrlSpace(0);  // The current page is not selected any more
    ASSERT_EQ(selected(), (std::vector<size_t>{1, 2}));

    pressKey(flowBox(), GDK_KEY_Up, GDK_ALT_MASK);
    runMainLoop();
    EXPECT_EQ(selected(), (std::vector<size_t>{0, 1}));
    pressKey(flowBox(), GDK_KEY_Down, GDK_ALT_MASK);
    runMainLoop();
    EXPECT_EQ(selected(), (std::vector<size_t>{1, 2}));

    GtkWidget* scroller = scrollerOf(flowBox());
    const auto first = boundsIn(card(0), scroller);
    EXPECT_TRUE(dragAndDrop(card(1), scroller, first.origin.x + 4, first.origin.y + 4));
    EXPECT_EQ(selected(), (std::vector<size_t>{0, 1}));

    // Showing the tab again is no change of page
    showTab(LAYERS_TAB);
    showTab(PAGES_TAB);
    EXPECT_EQ(selected(), (std::vector<size_t>{0, 1}));
}

TEST_F(SidebarReorderGtkTest, goingToAPageOutsideTheSelectionClearsIt) {
    makePages(4);
    ctrlSpace(1);
    ASSERT_EQ(selected(), (std::vector<size_t>{0, 1}));
    control->firePageSelected(size_t{1});
    EXPECT_EQ(selected(), (std::vector<size_t>{0, 1}));
    control->firePageSelected(size_t{3});
    EXPECT_TRUE(selected().empty());
    EXPECT_FALSE(gtk_widget_has_css_class(cardBox(card(0)), "is-selected"));
}

TEST_F(SidebarReorderGtkTest, hiddenSelectionDoesNotCount) {
    makePages(3);
    ctrlSpace(1);
    ctrlSpace(2);
    ASSERT_EQ(selected(), (std::vector<size_t>{0, 1, 2}));
    EXPECT_FALSE(deleteEnabled());

    showTab(LAYERS_TAB);
    EXPECT_TRUE(selected().empty()) << "Pages tab hidden";
    EXPECT_TRUE(deleteEnabled());
    showTab(PAGES_TAB);
    EXPECT_EQ(selected().size(), 3U);
    EXPECT_FALSE(deleteEnabled());

    control->setShowSidebar(false);
    waitFor([this] { return selected().empty(); });
    EXPECT_TRUE(selected().empty()) << "sidebar hidden";
    EXPECT_TRUE(deleteEnabled());
}

TEST_F(SidebarReorderGtkTest, deletePageWithAHiddenSelectionTakesOnlyTheCurrentPage) {
    makePages(4);
    const auto before = pages();
    ctrlSpace(1);
    ctrlSpace(2);
    control->setShowSidebar(false);
    waitFor([this] { return selected().empty(); });  // The sidebar slides out
    control->getPageController().deletePages(control->getPageController().selectedPages());
    EXPECT_EQ(pages(), (std::vector<PageRef>{before[1], before[2], before[3]}));
}

/// Escape, a swipe or the split view itself hide the sidebar without going through the action
TEST_F(SidebarReorderGtkTest, pageActionsFollowTheSidebarHoweverItIsHidden) {
    makePages(3);
    ctrlSpace(1);
    ctrlSpace(2);
    ASSERT_FALSE(deleteEnabled());
    GtkWidget* split =
            findWidget(GTK_WIDGET(control->getGtkWindow()), [](GtkWidget* w) { return ADW_IS_OVERLAY_SPLIT_VIEW(w); });
    ASSERT_NE(split, nullptr);

    adw_overlay_split_view_set_show_sidebar(ADW_OVERLAY_SPLIT_VIEW(split), false);
    EXPECT_TRUE(selected().empty());
    EXPECT_TRUE(deleteEnabled());

    adw_overlay_split_view_set_show_sidebar(ADW_OVERLAY_SPLIT_VIEW(split), true);
    waitFor([this] { return selected().size() == 3U; });
    EXPECT_EQ(selected().size(), 3U);
    EXPECT_FALSE(deleteEnabled());
}

TEST_F(SidebarReorderGtkTest, theCurrentPageChangedWhileHiddenIsInViewOnceShown) {
    makePages(20);
    control->setShowSidebar(false);
    ASSERT_TRUE(waitFor([this] { return isSidebarOut(*window); }));
    control->getScrollHandler()->jumpToPage(19);
    control->firePageSelected(size_t{19});
    runMainLoop();
    control->setShowSidebar(true);

    GtkWidget* scroller = scrollerOf(flowBox());
    waitFor([&] {
        if (!card(19)) {
            return false;
        }
        const graphene_rect_t card19 = boundsIn(card(19), scroller);
        return gtk_widget_get_height(scroller) > 0 && card19.size.height > 0 && card19.origin.y >= -1 &&
               card19.origin.y + card19.size.height <= gtk_widget_get_height(scroller) + 1;
    });
    ASSERT_TRUE(card(19));
    const graphene_rect_t bounds = boundsIn(card(19), scroller);
    EXPECT_GE(bounds.origin.y, -1);
    EXPECT_LE(bounds.origin.y + bounds.size.height, gtk_widget_get_height(scroller) + 1);
}

TEST_F(SidebarReorderGtkTest, theKeyboardStaysOutOfAHiddenSidebar) {
    makePages(3);
    GtkWidget* window = GTK_WIDGET(control->getGtkWindow());
    GtkWidget* side =
            findWidget(window, [](GtkWidget* w) { return g_strcmp0(gtk_widget_get_name(w), "sidebar") == 0; });
    ASSERT_NE(side, nullptr);
    const auto focusInSidebar = [&]() {
        GtkWidget* focus = gtk_root_get_focus(GTK_ROOT(window));
        return focus && gtk_widget_is_ancestor(focus, side);
    };
    gtk_widget_grab_focus(card(1));
    ASSERT_TRUE(focusInSidebar());

    control->setShowSidebar(false);
    ASSERT_TRUE(waitFor([this] { return isSidebarOut(*this->window); }));
    EXPECT_FALSE(focusInSidebar()) << "left behind";
    for (int i = 0; i < 100; ++i) {
        gtk_widget_child_focus(window, GTK_DIR_TAB_FORWARD);
        ASSERT_FALSE(focusInSidebar()) << "Tab number " << i;
    }

    control->setShowSidebar(true);
    EXPECT_TRUE(waitFor([this] { return gtk_widget_grab_focus(card(1)); }));
}

TEST_F(SidebarReorderGtkTest, deletingSeveralPagesIsOneUndoStep) {
    makePages(4);
    const auto before = pages();
    ctrlSpace(2);
    control->getPageController().deletePages(control->getPageController().selectedPages());
    EXPECT_EQ(pages(), (std::vector<PageRef>{before[1], before[3]}));
    control->getUndoRedoHandler()->undo();
    EXPECT_EQ(pages(), before);
}

TEST_F(SidebarReorderGtkTest, draggingAnUnselectedPageKeepsTheCurrentPageAndTheSelection) {
    makeVisiblePages(4);
    const auto before = pages();
    const PageRef current = control->getCurrentPage();
    GtkWidget* scroller = scrollerOf(flowBox());
    const auto third = boundsIn(card(2), scroller);

    ASSERT_TRUE(dragAndDrop(card(0), scroller, third.origin.x + third.size.width - 3,
                            third.origin.y + third.size.height / 2));
    runMainLoop();
    ASSERT_EQ(pages(), (std::vector<PageRef>{before[1], before[2], before[0], before[3]}));
    EXPECT_EQ(control->getCurrentPage(), current);
    {
        SCOPED_TRACE("drag");
        expectConsistent();
    }

    control->getUndoRedoHandler()->undo();
    runMainLoop();
    EXPECT_EQ(control->getCurrentPage(), current);
    {
        SCOPED_TRACE("undo");
        expectConsistent();
    }

    control->getUndoRedoHandler()->redo();
    runMainLoop();
    EXPECT_EQ(control->getCurrentPage(), current);
    {
        SCOPED_TRACE("redo");
        expectConsistent();
    }
}

/// The canvas picks a current page while it is told of the change, before the sidebar is
TEST_F(SidebarReorderGtkTest, currentPageMarkerFollowsInsertionsAndDeletions) {
    makeVisiblePages(4);
    const std::vector<std::pair<const char*, std::function<void()>>> changes = {
            {"insert before the current page",
             [this] { control->getPageBackgroundChangeController()->insertNewPage(0, false); }},
            {"undo of the insertion", [this] { control->getUndoRedoHandler()->undo(); }},
            {"redo of the insertion", [this] { control->getUndoRedoHandler()->redo(); }},
            {"deletion",
             [this] { control->getPageController().deletePages(control->getPageController().selectedPages()); }},
            {"undo of the deletion", [this] { control->getUndoRedoHandler()->undo(); }},
    };
    for (const auto& [name, change]: changes) {
        SCOPED_TRACE(name);
        change();
        runMainLoop();
        expectConsistent();
    }
}

TEST_F(SidebarReorderGtkTest, aDragThatIsGivenUpLeavesTheSelectionAlone) {
    makePages(3);
    {
        const Drag drag(card(2));
        ASSERT_TRUE(drag.content);
    }
    expectConsistent();
    ctrlSpace(1);
    {
        const Drag drag(card(2));
        ASSERT_TRUE(drag.content);
    }
    EXPECT_EQ(selected(), (std::vector<size_t>{0, 1}));
    expectConsistent();
}

TEST_F(SidebarReorderGtkTest, ctrlClickDownToOnePageMakesItCurrent) {
    makePages(3);
    ctrlSpace(2);
    ctrlSpace(0);
    EXPECT_EQ(control->getCurrentPageNo(), 2U);
    expectConsistent();
}

TEST_F(SidebarReorderGtkTest, aShiftRangeOfOnePageMakesItCurrent) {
    makePages(3);
    ctrlSpace(1);
    ctrlSpace(2);
    control->firePageSelected(size_t{1});
    pressKey(card(2), GDK_KEY_space, GDK_SHIFT_MASK);
    EXPECT_EQ(control->getCurrentPageNo(), 2U);
    expectConsistent();
}

TEST_F(SidebarReorderGtkTest, deletingPagesOfASelectionLeavesNoSelectionOfOne) {
    makePages(4);
    ctrlSpace(1);
    ctrlSpace(2);
    ctrlSpace(0);  // Selected: 1 and 2, current: 0
    ASSERT_EQ(selected(), (std::vector<size_t>{1, 2}));
    control->firePageDeleted(2);
    control->getDocument()->deletePage(DocumentWrite(*control->getDocument()), 2);
    control->getPageController().updatePageActions();
    runMainLoop();
    expectConsistent();
    // What is left is one page: a new selection starts from the current page
    ctrlSpace(2);
    EXPECT_EQ(selected(), (std::vector<size_t>{0, 2}));
}

}  // namespace
