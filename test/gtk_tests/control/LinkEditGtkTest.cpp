/*
 * Xournal++
 *
 * The dialog of a link: applying it is one undo step, and the link stays the same element
 *
 * @license GNU GPLv2 or later
 */

#include <cstdint>
#include <functional>
#include <memory>
#include <shared_mutex>
#include <string>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../Onlooker.h"
#include "control/tools/LinkHandler.h"
#include "model/DocumentWrite.h"
#include "model/Extras.h"
#include "model/Link.h"
#include "model/LinkTarget.h"
#include "undo/EditRecorder.h"
#include "undo/ElementSteps.h"
#include "undo/UndoRedoHandler.h"

#include "ToolFixture.h"

namespace {

GtkWidget* find(GtkWidget* root, const std::string& id) {
    if (const char* name = GTK_IS_BUILDABLE(root) ? gtk_buildable_get_buildable_id(GTK_BUILDABLE(root)) : nullptr;
        name && name == id) {
        return root;
    }
    for (GtkWidget* child = gtk_widget_get_first_child(root); child; child = gtk_widget_get_next_sibling(child)) {
        if (GtkWidget* found = find(child, id)) {
            return found;
        }
    }
    return nullptr;
}

/// A widget of any window
GtkWidget* findInWindows(const std::string& id) {
    GListModel* windows = gtk_window_get_toplevels();
    for (guint i = 0; i < g_list_model_get_n_items(windows); ++i) {
        auto* window = static_cast<GtkWidget*>(g_list_model_get_item(windows, i));
        g_object_unref(window);
        if (GtkWidget* found = find(window, id)) {
            return found;
        }
    }
    return nullptr;
}

class LinkEditGtk: public ::testing::Test, protected ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
        addStroke(300);
        auto link = std::make_unique<Link>();
        link->setText("before");
        link->setLink(std::make_shared<UrlTarget>("https://example.invalid/before"));
        link->setExtras(xoj::Extras({{"later", "value"}}));
        link->move(100, 100);
        this->id = link->getElementId();
        xoj::undo::insertAsStep(*control->getDocument(), *control->getUndoRedoHandler(), page,
                                *page->getSelectedLayer(), std::move(link));
        addStroke(400);
        handler = std::make_unique<LinkHandler>(xournal);
    }
    void TearDown() override {
        handler.reset();
        tearDown();
    }

    const Link* link() const { return dynamic_cast<const Link*>(page->findElement(id).element); }

    /// All elements of the page, in their order
    std::string content() const {
        std::shared_lock lock(*control->getDocument());
        std::string all;
        for (const Element* e: page->getSelectedLayer()->getElementsView()) {
            all += std::to_string(static_cast<uint64_t>(e->getElementId()));
            if (const auto* l = dynamic_cast<const Link*>(e)) {
                all += " '" + l->getText() + "' " + l->getLink()->toClipboardText() + " " +
                       std::to_string(l->getExtras().get().size()) + " " + std::to_string(l->getOrigin().x);
            }
            all += "|";
        }
        return all;
    }

    void openDialog() {
        const auto box = link()->getBoundingBox();
        handler->startEditing(page, static_cast<int>(box.x + box.width / 2), static_cast<int>(box.y + box.height / 2));
        pump();
        ASSERT_NE(findInWindows("btOk"), nullptr);
    }
    void apply(const char* text, const char* address) {
        gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(findInWindows("inpLinkEditText"))), text, -1);
        gtk_editable_set_text(GTK_EDITABLE(findInWindows("inpLinkEditURL")), address);
        g_signal_emit_by_name(findInWindows("btOk"), "clicked");
        pump();
    }

    std::unique_ptr<LinkHandler> handler;
    ElementId id = ElementId::NONE;
};

TEST_F(LinkEditGtk, applyingTheDialogIsOneStepAndTheLinkStaysTheSameElement) {
    auto* history = control->getUndoRedoHandler();
    const std::string before = content();
    std::string after;
    {
        xoj::test::Onlooker onlooker(*control, [this] { return content(); });
        openDialog();
        apply("after", "https://example.invalid/after");
        after = content();
        ASSERT_FALSE(onlooker.seen.empty());
        for (const std::string& seen: onlooker.seen) {
            EXPECT_EQ(seen, after);
        }
    }
    ASSERT_NE(link(), nullptr);
    EXPECT_EQ(link()->getText(), "after");
    EXPECT_EQ(link()->getLink()->toClipboardText(), "url:https://example.invalid/after");
    EXPECT_EQ(link()->getExtras().get().size(), 1U);
    EXPECT_DOUBLE_EQ(link()->getOrigin().x, 100);
    EXPECT_DOUBLE_EQ(link()->getOrigin().y, 100);
    EXPECT_EQ(page->getSelectedLayer()->indexOf(link()), 1);
    EXPECT_EQ(history->undoDescription(), "Undo: Edit link");

    xoj::test::Onlooker onlooker(*control, [this] { return content(); });
    history->undo();
    EXPECT_EQ(content(), before);
    ASSERT_FALSE(onlooker.seen.empty());
    for (const std::string& seen: onlooker.seen) {
        EXPECT_EQ(seen, before);
    }
    onlooker.seen.clear();
    history->redo();
    EXPECT_EQ(content(), after);
    ASSERT_FALSE(onlooker.seen.empty());
    for (const std::string& seen: onlooker.seen) {
        EXPECT_EQ(seen, after);
    }
    history->undo();
    history->undo();
    EXPECT_EQ(link(), nullptr);
    EXPECT_FALSE(history->canUndo());
}

TEST_F(LinkEditGtk, onlyWhatTheDialogShowsIsChanged) {
    auto* history = control->getUndoRedoHandler();
    {
        const DocumentWrite write(*control->getDocument());
        auto* changed = const_cast<Link*>(link());
        changed->setColor(Color(0xff112233U));
        changed->rotate(100, 100, 0.3);
    }
    const auto turned = link()->getTransformation();
    openDialog();
    apply("before", "https://example.invalid/before");
    EXPECT_EQ(history->undoDescription(), "Undo: Insert link") << "nothing was changed";
    openDialog();
    apply("after", "https://example.invalid/before");
    EXPECT_EQ(history->undoDescription(), "Undo: Edit link");
    EXPECT_EQ(link()->getColor(), Color(0xff112233U));
    EXPECT_TRUE(link()->getTransformation() == turned);
}

TEST_F(LinkEditGtk, aLinkWhichWentMeanwhileComesAsANewOne) {
    auto* history = control->getUndoRedoHandler();
    openDialog();
    {
        EditRecorder edit(*control->getDocument());
        const Element* gone = link();
        edit.remove(page, *page->getSelectedLayer(), {&gone, 1});
        history->addUndoAction(edit.finish("gone"));
    }
    const std::string before = content();
    apply("after", "https://example.invalid/after");
    EXPECT_EQ(link(), nullptr);
    ASSERT_EQ(elementCount(), 3U);
    const auto* added = dynamic_cast<const Link*>(page->getSelectedLayer()->getElementsView()[2]);
    ASSERT_NE(added, nullptr);
    EXPECT_EQ(added->getText(), "after");
    EXPECT_DOUBLE_EQ(added->getOrigin().x, 100);
    history->undo();
    EXPECT_EQ(content(), before);
}

}  // namespace
