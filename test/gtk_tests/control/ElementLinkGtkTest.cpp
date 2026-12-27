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
#include "../TextEditorTestPeer.h"
#include "control/ScrollHandler.h"
#include "control/pages/PageController.h"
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
        control->getPageController().insertPage(std::make_shared<XojPage>(595, 842), 1, false);
        control->getPageController().insertPage(std::make_shared<XojPage>(595, 842), 2, false);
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

    control->editLink();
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

    control->editLink();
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
    control->editLink();
    pump();
    GtkEditable* number = gtk_editable_get_delegate(GTK_EDITABLE(editor("linkEditorPage")));
    gtk_editable_set_text(number, "2");
    g_signal_emit_by_name(number, "activate");
    pump();
    EXPECT_EQ(address(a), "#page=2");
    control->getUndoRedoHandler()->undo();
    EXPECT_EQ(address(a), "#page=3");

    control->editLink();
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
    control->editLink();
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

namespace {
/// An open text editor at (100, 200) with "see here or there"
class TextLinkGtk: public ElementLinkGtk {
protected:
    void SetUp() override {
        ElementLinkGtk::SetUp();
        if (IsSkipped() || HasFatalFailure()) {
            return;
        }
        choose(TOOL_TEXT);
        openEditor();
        TextEditorTestPeer::commitString(te(), "see here or there");
        pump();
    }
    void openEditor() {
        view->startText(100, 200);
        ASSERT_NE(te(), nullptr);
        te()->mouseReleased();
        pump();
    }
    TextEditor* te() { return view->getTextEditor(); }
    void selectWords(int from, int to) {
        GtkTextIter a, b;
        gtk_text_buffer_get_iter_at_offset(TextEditorTestPeer::buffer(te()), &a, from);
        gtk_text_buffer_get_iter_at_offset(TextEditorTestPeer::buffer(te()), &b, to);
        gtk_text_buffer_select_range(TextEditorTestPeer::buffer(te()), &b, &a);
        te()->updateFormattingActions();
    }
    /// The linked words with where they lead, e.g. "[here=#page=3]"
    std::string links(const Text& text) {
        std::string res;
        for (size_t i = 0; i < text.getText().size(); ++i) {
            if (const auto range = text.getLinkRangeAt(i); range && range->first == i) {
                res += "[" + text.getText().substr(i, range->second - i) + "=" +
                       toLinkAddress(text.getLinkAtByteOffset(i), *control->getDocument()) + "]";
            }
        }
        return res;
    }
    std::string links() { return links(*te()->getTextElement()); }
    /// In the popover
    void enter(const char* address) {
        control->editLink();
        pump();
        ASSERT_TRUE(gtk_widget_get_visible(editor("linkEditor")));
        gtk_editable_set_text(GTK_EDITABLE(editor("linkEditorAddress")), address);
        g_signal_emit_by_name(editor("linkEditorAddress"), "activate");
        pump();
    }
    xoj::util::Point<double> middleOf(int index) {
        PangoRectangle r;
        pango_layout_index_to_pos(te()->getUpToDateLayout(), index, &r);
        return te()->getTextElement()->getTransformation() *
               xoj::util::Point<double>((r.x + 0.5 * r.width) / PANGO_SCALE, (r.y + 0.5 * r.height) / PANGO_SCALE);
    }
};
}  // namespace

TEST_F(TextLinkGtk, theSelectedWordsInOneStep) {
    selectWords(4, 8);
    const size_t history = TextEditorTestPeer::historySize(te());
    enter("example.org");
    EXPECT_EQ(links(), "[here=https://example.org]");
    EXPECT_EQ(TextEditorTestPeer::historySize(te()), history + 1);
    GtkTextIter a, b;
    ASSERT_TRUE(gtk_text_buffer_get_selection_bounds(TextEditorTestPeer::buffer(te()), &a, &b)) << "still selected";
    EXPECT_EQ(gtk_text_iter_get_offset(&a), 4);
    EXPECT_EQ(gtk_text_iter_get_offset(&b), 8);
    // Not gtk_widget_has_focus: without a keyboard, a compositor does not activate the window
    EXPECT_EQ(gtk_window_get_focus(control->getGtkWindow()), xournal->getWidget()) << "the keys go to the text again";
    EXPECT_TRUE(te()->undoTextEdit());
    EXPECT_EQ(links(), "");
    EXPECT_TRUE(te()->redoTextEdit());
    EXPECT_EQ(links(), "[here=https://example.org]");

    // On the page, and undone there as part of the text
    view->endText();
    pump();
    const auto elements = page->getSelectedLayer()->getElementsView();
    ASSERT_EQ(elements.size(), 1U);
    EXPECT_EQ(links(static_cast<const Text&>(*elements[0])), "[here=https://example.org]");
}

TEST_F(TextLinkGtk, theLinkAtTheCursor) {
    te()->setLink(4, 11, toPage(2));
    TextEditorTestPeer::placeCursor(te(), 6);
    control->editLink();
    pump();
    EXPECT_EQ(gtk_spin_button_get_value(GTK_SPIN_BUTTON(editor("linkEditorPage"))), 3);
    EXPECT_TRUE(gtk_widget_get_visible(editor("linkEditorRemove")));
    g_signal_emit_by_name(editor("linkEditorRemove"), "clicked");
    pump();
    EXPECT_EQ(links(), "") << "the whole link, not a word of it";
    EXPECT_TRUE(te()->undoTextEdit());
    EXPECT_EQ(links(), "[here or=#page=3]");
}

TEST_F(TextLinkGtk, theWordAtTheCursor) {
    for (const int at: {4, 6, 8}) {
        TextEditorTestPeer::placeCursor(te(), at);
        enter("example.org");
        EXPECT_EQ(links(), "[here=https://example.org]") << at;
        EXPECT_TRUE(te()->undoTextEdit());
    }
}

TEST_F(TextLinkGtk, noWordNoPopover) {
    selectWords(0, 17);
    TextEditorTestPeer::commitString(te(), "a  b");
    TextEditorTestPeer::placeCursor(te(), 2);
    control->editLink();
    pump();
    GtkWidget* popover = findWidget(xournal->getWidget(), "linkEditor");
    EXPECT_TRUE(!popover || !gtk_widget_get_visible(popover));
}

TEST_F(TextLinkGtk, partlyLinkedWordsAreMixed) {
    te()->setLink(4, 8, toPage(2));
    selectWords(0, 8);
    ASSERT_TRUE(te()->getWordsToLink());
    EXPECT_FALSE(te()->getWordsToLink()->current.has_value());
    EXPECT_FALSE(te()->getFormatState().link.has_value());
    selectWords(5, 7);
    ASSERT_TRUE(te()->getFormatState().link.has_value());
    EXPECT_TRUE(sameTarget(*te()->getFormatState().link, toPage(2)));
    selectWords(9, 11);
    ASSERT_TRUE(te()->getFormatState().link.has_value());
    EXPECT_EQ(*te()->getFormatState().link, nullptr);
}

TEST_F(TextLinkGtk, theCommandIsThereWhileEditing) {
    auto* action = g_action_map_lookup_action(G_ACTION_MAP(window->getWindow()), "edit-link");
    EXPECT_TRUE(g_action_get_enabled(action));
    view->endText();
    pump();
    EXPECT_FALSE(g_action_get_enabled(action));
}

TEST_F(TextLinkGtk, anAddressPastedOverWordsLinksThem) {
    selectWords(4, 8);
    TextEditorTestPeer::insertPasted(te(), " https://example.org/a?b \n");
    EXPECT_EQ(te()->getTextElement()->getText(), "see here or there");
    EXPECT_EQ(links(), "[here=https://example.org/a?b]");
    EXPECT_TRUE(te()->undoTextEdit());
    EXPECT_EQ(links(), "");

    // Anything else replaces the words
    for (const char* text: {"example.org", "https://a.org and more", "https://a.org\nhttps://b.org", "https://",
                            "file:///etc/passwd", "javascript:alert(1)"}) {
        selectWords(4, 8);
        TextEditorTestPeer::insertPasted(te(), text);
        EXPECT_EQ(te()->getTextElement()->getText(), std::string("see ") + text + " or there");
        EXPECT_EQ(links(), "");
        EXPECT_TRUE(te()->undoTextEdit());
    }
    // An address in the text is replaced by the new one, and without a selection there is nothing to link
    selectWords(0, 17);
    TextEditorTestPeer::commitString(te(), "https://old.org");
    selectWords(0, 15);
    TextEditorTestPeer::insertPasted(te(), "https://new.org");
    EXPECT_EQ(te()->getTextElement()->getText(), "https://new.org");
    TextEditorTestPeer::moveCursorToEnd(te());
    TextEditorTestPeer::insertPasted(te(), "https://b.org");
    EXPECT_EQ(te()->getTextElement()->getText(), "https://new.orghttps://b.org");
    EXPECT_EQ(links(), "");
}

TEST_F(TextLinkGtk, ctrlClickWhileEditingFollows) {
    te()->setLink(4, 8, toPage(2));
    const auto here = middleOf(5);
    click(here.x, here.y);
    EXPECT_EQ(control->getCurrentPageNo(), 0u) << "a plain click places the cursor";
    ASSERT_NE(te(), nullptr);
    view->updateHover(pos(here.x, here.y));
    EXPECT_FALSE(PageViewTestPeer::linkHovered(view));
    view->updateHover(pos(here.x, here.y, GDK_CONTROL_MASK));
    EXPECT_TRUE(PageViewTestPeer::linkHovered(view));
    click(here.x, here.y, GDK_CONTROL_MASK);
    EXPECT_EQ(control->getCurrentPageNo(), 2u);
}

TEST_F(TextLinkGtk, wordsOnThePageAreFollowed) {
    te()->setLink(4, 8, toPage(2));
    const auto here = middleOf(5);
    const auto see = middleOf(1);
    view->endText();
    pump();
    choose(TOOL_HAND);
    click(see.x, see.y);
    EXPECT_EQ(control->getCurrentPageNo(), 0u);
    click(here.x, here.y);
    EXPECT_EQ(control->getCurrentPageNo(), 2u);
}

TEST_F(TextLinkGtk, ctrlClickOnTheWordsOfASelectedText) {
    te()->setLink(4, 8, toPage(2));
    const auto here = middleOf(5);
    const auto see = middleOf(1);
    view->endText();
    pump();
    select({page->getSelectedLayer()->getElements()[0].get()});
    EXPECT_TRUE(sameTarget(xournal->getSelection()->getLinkAt(here.x, here.y), toPage(2)));
    EXPECT_EQ(xournal->getSelection()->getLinkAt(see.x, see.y), nullptr);
}
