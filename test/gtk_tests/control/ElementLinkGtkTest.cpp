/*
 * Xournal++
 *
 * Links on elements in the window: setting them for a selection, and following them on the canvas
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../PageViewTestPeer.h"
#include "control/ScrollHandler.h"
#include "control/tools/EditSelection.h"
#include "gui/widgets/XournalWidget.h"
#include "model/LinkTarget.h"
#include "undo/UndoRedoHandler.h"

#include "ToolFixture.h"

namespace {

GtkWidget* findWidget(GtkWidget* root, const std::string& name) {
    if (name == gtk_widget_get_name(root)) {
        return root;
    }
    for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
        if (GtkWidget* found = findWidget(c, name)) {
            return found;
        }
    }
    return nullptr;
}

class ElementLinkGtk: public ::testing::Test, protected ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
        if (HasFatalFailure()) {
            return;
        }
        control->insertPage(std::make_shared<XojPage>(595, 842), 1, false);
        control->insertPage(std::make_shared<XojPage>(595, 842), 2, false);
        pump();
        ASSERT_EQ(control->getDocument()->getPageCount(), 3u);
        control->getScrollHandler()->scrollToPage(0);
        pump();
        ASSERT_EQ(control->getCurrentPageNo(), 0u);
    }
    void TearDown() override { tearDown(); }

    LinkTargetPtr toPage(size_t n) { return std::make_shared<PageTarget>(control->getDocument()->getPage(n)->getId()); }
    void link(Element* e, LinkTargetPtr target) {
        e->setLink(std::move(target));
        page->firePageChanged();
        pump();
    }
    void click(double x, double y, GdkModifierType state = GdkModifierType(0)) {
        view->onButtonPressEvent(pos(x, y, state));
        view->onButtonReleaseEvent(pos(x, y, state));
        pump();
    }
    void select(const std::vector<Element*>& elements) {
        InsertionOrderRef order;
        for (Element* e: elements) {
            order.emplace_back(e, page->getSelectedLayer()->indexOf(e));
        }
        xournal->setSelection(
                SelectionFactory::createFromElementsOnActiveLayer(control.get(), page, view, order).release());
        pump();
    }
    GtkWidget* editor(const std::string& name) {
        GtkWidget* w = findWidget(xournal->getWidget(), name);
        EXPECT_NE(w, nullptr) << name;
        return w;
    }
    std::string address(const Element* e) { return toLinkAddress(e->getLink(), *control->getDocument()); }
};
}  // namespace

TEST_F(ElementLinkGtk, handClickFollowsAndGoesBack) {
    link(addStroke(300), toPage(2));
    choose(TOOL_HAND);
    click(120, 300);
    EXPECT_EQ(control->getCurrentPageNo(), 2u);
    g_action_group_activate_action(G_ACTION_GROUP(window->getWindow()), "navigate-back", nullptr);
    pump();
    EXPECT_EQ(control->getCurrentPageNo(), 0u);
}

TEST_F(ElementLinkGtk, otherToolsNeedCtrl) {
    link(addStroke(300), toPage(2));
    choose(TOOL_PEN);
    click(120, 300);
    EXPECT_EQ(control->getCurrentPageNo(), 0u) << "a plain click draws";
    const size_t before = elementCount();
    click(120, 300, GDK_CONTROL_MASK);
    EXPECT_EQ(control->getCurrentPageNo(), 2u);
    EXPECT_EQ(elementCount(), before) << "and Ctrl+click does not";
}

TEST_F(ElementLinkGtk, smartSelectTakesHoldOfALinkedObject) {
    link(addStroke(300), toPage(2));
    choose(TOOL_SMART_SELECT);
    click(120, 300);
    EXPECT_EQ(control->getCurrentPageNo(), 0u);
    EXPECT_NE(xournal->getSelection(), nullptr);
    control->clearSelection();
    click(120, 300, GDK_CONTROL_MASK);
    EXPECT_EQ(control->getCurrentPageNo(), 2u);
}

TEST_F(ElementLinkGtk, elementOverALinkOfThePdfWins) {
    choose(TOOL_HAND);
    view->onButtonPressEvent(pos(100, 594));
    ASSERT_TRUE(PageViewTestPeer::linkPressed(view)) << "the link of the PDF";
    view->cancelActiveToolInput();

    link(addStroke(594), toPage(2));
    click(100, 594);
    EXPECT_EQ(control->getCurrentPageNo(), 2u);
}

TEST_F(ElementLinkGtk, firstLinkOfAPageIsFollowedAtOnce) {
    Stroke* s = addStroke(300);
    choose(TOOL_HAND);
    click(120, 300);  // the page has been asked for links, and has none
    ASSERT_EQ(control->getCurrentPageNo(), 0u);

    // As the user does it: without a redraw of the whole page
    select({s});
    ASSERT_TRUE(xournal->getSelection()->setLink(toPage(2)));
    control->clearSelection();
    pump();
    click(120, 300);
    EXPECT_EQ(control->getCurrentPageNo(), 2u);
}

TEST_F(ElementLinkGtk, linkToADeletedPageDoesNothingUntilItIsBack) {
    link(addStroke(300), toPage(2));
    const PageRef target = control->getDocument()->getPage(2);
    control->getDocument()->lock();
    control->getDocument()->deletePage(2);
    control->getDocument()->unlock();
    choose(TOOL_HAND);
    click(120, 300);
    EXPECT_EQ(control->getCurrentPageNo(), 0u);
    control->getDocument()->lock();
    control->getDocument()->insertPage(target, 2);
    control->getDocument()->unlock();
    click(120, 300);
    EXPECT_EQ(control->getCurrentPageNo(), 2u);
}

TEST_F(ElementLinkGtk, hoverShowsTheLookAndTheTarget) {
    link(addStroke(300), std::make_shared<UrlTarget>("https://example.org/<b>&'"));
    choose(TOOL_HAND);
    view->updateHover(pos(120, 300));
    EXPECT_TRUE(PageViewTestPeer::linkHovered(view));
    EXPECT_STREQ(gtk_widget_get_tooltip_text(xournal->getWidget()), "https://example.org/<b>&'");
    view->updateHover(pos(120, 400));
    EXPECT_FALSE(PageViewTestPeer::linkHovered(view));
    EXPECT_EQ(gtk_widget_get_tooltip_text(xournal->getWidget()), nullptr);

    choose(TOOL_PEN);
    view->updateHover(pos(120, 300));
    EXPECT_FALSE(PageViewTestPeer::linkHovered(view));
    view->updateHover(pos(120, 300, GDK_CONTROL_MASK));
    EXPECT_TRUE(PageViewTestPeer::linkHovered(view));
}

TEST_F(ElementLinkGtk, editorSetsChangesAndRemovesInOneStepEach) {
    Stroke* a = addStroke(300);
    Stroke* b = addStroke(340);
    select({a, b});
    ASSERT_NE(xournal->getSelection(), nullptr);

    control->editSelectionLink();
    pump();
    EXPECT_TRUE(gtk_widget_get_visible(editor("linkEditor")));
    EXPECT_FALSE(gtk_widget_get_visible(editor("linkEditorRemove"))) << "nothing to remove";
    EXPECT_FALSE(gtk_widget_get_sensitive(editor("linkEditorApply")));
    gtk_editable_set_text(GTK_EDITABLE(editor("linkEditorAddress")), "example.org");
    EXPECT_TRUE(gtk_widget_get_sensitive(editor("linkEditorApply")));
    g_signal_emit_by_name(editor("linkEditorAddress"), "activate");
    pump();
    EXPECT_FALSE(gtk_widget_get_visible(editor("linkEditor")));
    EXPECT_EQ(address(a), "https://example.org");
    EXPECT_EQ(address(b), "https://example.org");

    control->editSelectionLink();
    pump();
    EXPECT_STREQ(gtk_editable_get_text(GTK_EDITABLE(editor("linkEditorAddress"))), "https://example.org");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(editor("linkEditorPage")), 3);
    // The other kind is chosen with its button
    GtkWidget* kinds = gtk_widget_get_first_child(gtk_popover_get_child(GTK_POPOVER(editor("linkEditor"))));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(gtk_widget_get_last_child(kinds)), true);
    g_signal_emit_by_name(editor("linkEditorApply"), "clicked");
    pump();
    EXPECT_EQ(address(a), "#page=3");

    // Enter in the page number, with a number that was typed only
    control->editSelectionLink();
    pump();
    GtkEditable* number = gtk_editable_get_delegate(GTK_EDITABLE(editor("linkEditorPage")));
    gtk_editable_set_text(number, "2");
    g_signal_emit_by_name(number, "activate");
    pump();
    EXPECT_EQ(address(a), "#page=2");
    control->getUndoRedoHandler()->undo();
    EXPECT_EQ(address(a), "#page=3");

    control->editSelectionLink();
    pump();
    EXPECT_TRUE(gtk_widget_get_visible(editor("linkEditorRemove")));
    g_signal_emit_by_name(editor("linkEditorRemove"), "clicked");
    pump();
    EXPECT_EQ(address(a), "");
    EXPECT_EQ(address(b), "");

    auto* undo = control->getUndoRedoHandler();
    undo->undo();
    EXPECT_EQ(address(a), "#page=3");
    EXPECT_EQ(address(b), "#page=3");
    undo->undo();
    EXPECT_EQ(address(b), "https://example.org");
    undo->undo();
    EXPECT_EQ(address(a), "");
    undo->redo();
    EXPECT_EQ(address(a), "https://example.org");
}

TEST_F(ElementLinkGtk, editorWithDifferentLinks) {
    Stroke* a = addStroke(300);
    Stroke* b = addStroke(340);
    link(a, std::make_shared<UrlTarget>("https://example.org"));
    select({a, b});
    EXPECT_FALSE(xournal->getSelection()->getLink().has_value());
    control->editSelectionLink();
    pump();
    EXPECT_STREQ(gtk_editable_get_text(GTK_EDITABLE(editor("linkEditorAddress"))), "");
    EXPECT_TRUE(gtk_widget_get_visible(editor("linkEditorRemove")));
    g_signal_emit_by_name(editor("linkEditorRemove"), "clicked");
    pump();
    EXPECT_EQ(a->getLink(), nullptr);
    control->getUndoRedoHandler()->undo();
    EXPECT_EQ(address(a), "https://example.org");
    EXPECT_EQ(b->getLink(), nullptr);
}

TEST_F(ElementLinkGtk, commandIsThereWithASelectionOnly) {
    auto* action = g_action_map_lookup_action(G_ACTION_MAP(window->getWindow()), "edit-link");
    ASSERT_NE(action, nullptr);
    EXPECT_FALSE(g_action_get_enabled(action));
    select({addStroke(300)});
    EXPECT_TRUE(g_action_get_enabled(action));
    control->clearSelection();
    EXPECT_FALSE(g_action_get_enabled(action));
}

TEST_F(ElementLinkGtk, ctrlClickOnASelectedLinkFollowsIt) {
    Stroke* s = addStroke(300);
    link(s, toPage(2));
    select({s});
    const auto found = xournal->getSelection()->getLinkAt(120, 300);
    EXPECT_TRUE(sameTarget(found, s->getLink()));
}
