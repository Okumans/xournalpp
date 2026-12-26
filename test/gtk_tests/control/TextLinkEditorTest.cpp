/*
 * Xournal++
 *
 * Links on words in a real text editor
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <optional>
#include <string>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../TextEditorTestPeer.h"
#include "control/Control.h"
#include "control/ToolHandler.h"
#include "control/files/DocumentOpener.h"
#include "control/settings/Settings.h"
#include "control/stylebar/TextEditorStyleProvider.h"
#include "control/tools/TextEditor.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/XournalView.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/widgets/XournalWidget.h"
#include "model/LinkTarget.h"
#include "model/Text.h"
#include "util/Color.h"

namespace {
LinkTargetPtr url(const std::string& host) { return std::make_shared<UrlTarget>("https://" + host); }

void pump() {
    while (g_main_context_iteration(nullptr, false)) {}
}

class TextLinkEditorTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.TextLinkEditorTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));
        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        window->show(nullptr);
        pump();
        te = std::make_unique<TextEditor>(control.get(), control->getCurrentPage(), window->getXournal()->getWidget(),
                                          100, 100);
    }

    void TearDown() override {
        te.reset();
        window.reset();
        pump();
        control.reset();
        g_clear_object(&app);
        pump();
    }

    void type(const char* text) { TextEditorTestPeer::commitString(te.get(), text); }
    void select(int from, int to) {
        GtkTextIter a, b;
        gtk_text_buffer_get_iter_at_offset(TextEditorTestPeer::buffer(te.get()), &a, from);
        gtk_text_buffer_get_iter_at_offset(TextEditorTestPeer::buffer(te.get()), &b, to);
        gtk_text_buffer_select_range(TextEditorTestPeer::buffer(te.get()), &b, &a);
    }
    /// One letter per byte of the text: the first of the address, or . (no link)
    std::string map() const {
        std::string result;
        const Text& text = *te->getTextElement();
        for (size_t i = 0; i < text.getText().size(); ++i) {
            const auto link = text.getLinkAtByteOffset(i);
            result += link ? link->toClipboardText().substr(std::string("url:https://").size(), 1) : ".";
        }
        return result;
    }
    bool press(guint keyval, int state) {
        KeyEvent e{};
        e.keyval = keyval;
        e.state = static_cast<GdkModifierType>(state);
        return te->onKeyPressEvent(e);
    }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
    std::unique_ptr<TextEditor> te;
};
}  // namespace

TEST_F(TextLinkEditorTest, TypingInsideExtendsTheLinkAndTypingAtItsEndsDoesNot) {
    type("one two three");
    te->setLink(4, 7, url("a.org"));
    EXPECT_EQ(map(), "....aaa......");
    TextEditorTestPeer::placeCursor(te.get(), 7);
    type("s");
    EXPECT_EQ(map(), "....aaa.......");
    TextEditorTestPeer::placeCursor(te.get(), 4);
    type("x");
    EXPECT_EQ(map(), ".....aaa.......");
    TextEditorTestPeer::placeCursor(te.get(), 6);
    type("Y");
    EXPECT_EQ(map(), ".....aaaa.......");

    // At the end of the text, too
    te->setLink(0, 16, url("b.org"));
    TextEditorTestPeer::moveCursorToEnd(te.get());
    type("!");
    EXPECT_EQ(map(), "bbbbbbbbbbbbbbbb.");
}

TEST_F(TextLinkEditorTest, SplittingMergingDeletingAndUndo) {
    type("abcdef");
    te->setLink(0, 6, url("a.org"));
    te->setLink(2, 4, nullptr);
    EXPECT_EQ(map(), "aa..aa");
    select(2, 4);
    TextEditorTestPeer::backspace(te.get());
    EXPECT_EQ(map(), "aaaa");
    ASSERT_EQ(te->getTextElement()->getStyleRuns().size(), 1U) << "the halves are one again";
    te->setLink(1, 2, url("b.org"));
    select(0, 3);
    te->setBold(true);
    EXPECT_EQ(map(), "abaa");
    te->setLink(2, 99, nullptr);
    EXPECT_EQ(map(), "ab..") << "the text has become shorter than the range";
    te->setLink(98, 99, url("c.org"));
    EXPECT_EQ(map(), "ab..");

    for (const char* expected: {"abaa", "abaa", "aaaa", "aa..aa", "aaaaaa", "......"}) {
        EXPECT_TRUE(te->undoTextEdit());
        EXPECT_EQ(map(), expected);
    }
    EXPECT_TRUE(te->redoTextEdit());
    EXPECT_EQ(map(), "aaaaaa");
}

TEST_F(TextLinkEditorTest, SettingALinkKeepsTheSelection) {
    type("one two");
    select(0, 3);
    te->setLink(0, 3, url("a.org"));
    GtkTextIter a, b;
    ASSERT_TRUE(gtk_text_buffer_get_selection_bounds(TextEditorTestPeer::buffer(te.get()), &a, &b));
    EXPECT_EQ(gtk_text_iter_get_offset(&a), 0);
    EXPECT_EQ(gtk_text_iter_get_offset(&b), 3);
}

// The history once kept the runs as text, in which the target of a deleted page has no name
TEST_F(TextLinkEditorTest, UndoKeepsTheVeryTarget) {
    type("one");
    const LinkTargetPtr page = std::make_shared<PageTarget>(PageId{4711});
    te->setLink(0, 3, page);
    te->setLink(0, 3, nullptr);
    EXPECT_TRUE(te->undoTextEdit());
    const auto link = te->getTextElement()->getLinkAtByteOffset(1);
    ASSERT_TRUE(link);
    EXPECT_TRUE(sameTarget(link, page));
}

// A double-click on the first half of the first letter puts the cursor there. It once took the word before as well.
TEST_F(TextLinkEditorTest, TheWordAtItsVeryStart) {
    type("one two three");
    for (const int at: {4, 5, 7}) {
        TextEditorTestPeer::placeCursor(te.get(), at);
        te->selectAtCursor(TextEditor::SelectType::WORD);
        GtkTextIter a, b;
        ASSERT_TRUE(gtk_text_buffer_get_selection_bounds(TextEditorTestPeer::buffer(te.get()), &a, &b));
        EXPECT_EQ(gtk_text_iter_get_offset(&a), 4) << at;
        EXPECT_EQ(gtk_text_iter_get_offset(&b), 7) << at;
    }
}
