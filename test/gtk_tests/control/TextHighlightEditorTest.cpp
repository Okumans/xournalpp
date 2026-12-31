/*
 * Xournal++
 *
 * Highlighting text in a real text editor: selection, typing, undo, key and action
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
#include "model/Text.h"
#include "model/TextHighlightAttribute.h"
#include "util/Color.h"

namespace {
constexpr Color YELLOW{0x80ffe066U};
constexpr Color GREEN{0x808ce99aU};

void pump() {
    while (g_main_context_iteration(nullptr, false)) {}
}

class TextHighlightEditorTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.TextHighlightEditorTest.t" + std::to_string(++appCounter);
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
        control->getToolHandler()->setTextHighlightColor(YELLOW);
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
    /// One letter per character of the text: y(ellow), g(reen), ? (another color) or . (none)
    std::string map() const {
        std::string result;
        const Text& text = *te->getTextElement();
        for (size_t i = 0; i < text.getText().size(); ++i) {
            const auto h = text.getHighlightAtByteOffset(i);
            result += !h ? '.' : *h == YELLOW ? 'y' : *h == GREEN ? 'g' : '?';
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

TEST_F(TextHighlightEditorTest, SelectionKeyAndUndo) {
    type("one two three");
    select(4, 7);
    EXPECT_FALSE(te->isCurrentHighlighted());
    EXPECT_TRUE(press(GDK_KEY_H, GDK_CONTROL_MASK | GDK_SHIFT_MASK));
    EXPECT_EQ(map(), "....yyy......");
    EXPECT_TRUE(te->isCurrentHighlighted());

    // Partly highlighted: the key highlights the rest first
    select(2, 9);
    EXPECT_FALSE(te->isCurrentHighlighted());
    EXPECT_FALSE(te->getFormatState().highlight.has_value());
    EXPECT_TRUE(press(GDK_KEY_H, GDK_CONTROL_MASK | GDK_SHIFT_MASK));
    EXPECT_EQ(map(), "..yyyyyyy....");
    EXPECT_TRUE(press(GDK_KEY_h, GDK_CONTROL_MASK | GDK_SHIFT_MASK));
    EXPECT_EQ(map(), ".............");

    EXPECT_TRUE(te->undoTextEdit());
    EXPECT_EQ(map(), "..yyyyyyy....");
    EXPECT_TRUE(te->undoTextEdit());
    EXPECT_EQ(map(), "....yyy......");
    EXPECT_TRUE(te->redoTextEdit());
    EXPECT_EQ(map(), "..yyyyyyy....");
}

TEST_F(TextHighlightEditorTest, TypingSplittingAndDeleting) {
    type("ab");
    te->setHighlighted(true);
    EXPECT_TRUE(te->isCurrentHighlighted());
    type("c");
    type("d");
    EXPECT_EQ(map(), "..yy");
    te->setHighlighted(false);
    type("e");
    EXPECT_EQ(map(), "..yy.");

    // Inside of the range new text belongs to it, unless turned off
    TextEditorTestPeer::placeCursor(te.get(), 3);
    type("X");
    EXPECT_EQ(map(), "..yyy.");
    TextEditorTestPeer::placeCursor(te.get(), 3);
    te->setHighlighted(false);
    type("-");
    EXPECT_EQ(map(), "..y.yy.");
    select(3, 4);
    TextEditorTestPeer::backspace(te.get());
    EXPECT_EQ(map(), "..yyy.");
    ASSERT_EQ(te->getTextElement()->getStyleRuns().size(), 1U) << "the halves are one again";
    select(1, 4);
    TextEditorTestPeer::backspace(te.get());
    EXPECT_EQ(map(), ".y.");
}

// At its end a highlight behaves as the text color does
TEST_F(TextHighlightEditorTest, TypingAtTheEndIsAsWithTheColor) {
    const Color red(0xffff0000U);
    type("abcd");
    select(1, 3);
    te->setColor(red);
    te->setHighlight(GREEN);
    for (const int at: {1, 3}) {
        TextEditorTestPeer::placeCursor(te.get(), at);
        type("x");
    }
    TextEditorTestPeer::moveCursorToEnd(te.get());
    type("x");
    const Text& text = *te->getTextElement();
    for (size_t i = 0; i < text.getText().size(); ++i) {
        EXPECT_EQ(text.getColorAtByteOffset(i) == red, text.getHighlightAtByteOffset(i) == GREEN) << i;
    }
}

TEST_F(TextHighlightEditorTest, StyleBarShowsTheHighlightOfTheSelection) {
    type("abcd");
    xoj::stylebar::EditorContext context;
    select(0, 2);
    te->setHighlight(GREEN);
    select(0, 4);
    context.format = te->getFormatState();
    EXPECT_FALSE(xoj::stylebar::makeEditorState(context).textHighlight);
    select(0, 2);
    context.format = te->getFormatState();
    const auto state = xoj::stylebar::makeEditorState(context);
    EXPECT_TRUE(state.showTextHighlight);
    ASSERT_TRUE(state.textHighlight);
    EXPECT_EQ(*state.textHighlight, GREEN);
}

TEST_F(TextHighlightEditorTest, SelectionStaysVisibleOnAHighlight) {
    type("abcd");
    select(0, 2);
    te->setHighlight(GREEN);
    select(1, 4);
    TextEditorTestPeer::invalidateLayout(te.get());
    PangoAttrList* attributes = pango_layout_get_attributes(te->getUpToDateLayout());
    const auto at = [&](int index) {
        struct {
            bool highlight = false, selection = false, translucent = false;
        } found;
        GSList* list = pango_attr_list_get_attributes(attributes);
        for (GSList* i = list; i; i = i->next) {
            auto* a = static_cast<PangoAttribute*>(i->data);
            if (a->start_index <= guint(index) && guint(index) < a->end_index) {
                found.highlight |= xoj::text::highlightColorOf(a).has_value();
                found.selection |= a->klass->type == PANGO_ATTR_BACKGROUND;
                found.translucent |= a->klass->type == PANGO_ATTR_BACKGROUND_ALPHA;
            }
            pango_attribute_destroy(a);
        }
        g_slist_free(list);
        return std::string(found.highlight ? "h" : "") + (found.selection ? "s" : "") + (found.translucent ? "t" : "");
    };
    EXPECT_EQ(at(0), "h");
    EXPECT_EQ(at(1), "hst");
    EXPECT_EQ(at(2), "s");
}

TEST_F(TextHighlightEditorTest, TheActionIsThereWhileATextIsEdited) {
    auto* actions = G_ACTION_GROUP(window->getWindow());
    const auto state = [&]() {
        g_autoptr(GVariant) v = g_action_group_get_action_state(actions, "text-highlight");
        return v && g_variant_get_boolean(v);
    };
    type("ab");
    EXPECT_TRUE(g_action_group_get_action_enabled(actions, "text-highlight"));
    EXPECT_FALSE(state());
    select(0, 2);
    te->setHighlighted(true);
    EXPECT_TRUE(state());
    te.reset();
    EXPECT_FALSE(state());
    EXPECT_FALSE(g_action_group_get_action_enabled(actions, "text-highlight"));
}

TEST_F(TextHighlightEditorTest, StylesChosenBeforeTypingAddUp) {
    const double size = te->getTextElement()->getFontSize();
    type("a ");
    te->setBold(true);
    te->setItalic(true);
    te->adjustFontSize(1);
    te->adjustFontSize(1);
    te->setHighlighted(true);
    te->setAttribute(Text::UNDERLINE, true);
    EXPECT_TRUE(te->isCurrentBold());
    EXPECT_TRUE(te->isCurrentItalic());
    EXPECT_EQ(te->getFormatState().fontSize, size + 2);
    type("hi");

    const Text& text = *te->getTextElement();
    const XojFont font = text.getFontAtByteOffset(2);
    EXPECT_TRUE(Text::isBold(font)) << font.asString();
    EXPECT_TRUE(Text::isItalic(font)) << font.asString();
    EXPECT_EQ(font.getSize(), size + 2);
    EXPECT_EQ(map(), "..yy");
    EXPECT_EQ(text.getAttributesAtByteOffset(2), uint32_t(Text::UNDERLINE));

    // Each choice is a step: undo takes back the last one only
    te->setBold(false);
    EXPECT_FALSE(te->isCurrentBold());
    EXPECT_TRUE(te->isCurrentItalic());
    EXPECT_TRUE(te->undoTextEdit());
    EXPECT_TRUE(te->isCurrentBold());
    EXPECT_TRUE(te->isCurrentItalic());
    EXPECT_EQ(te->getFormatState().fontSize, size + 2);
}

TEST_F(TextHighlightEditorTest, AStyleTurnedOffInsideStyledWordsStaysOff) {
    const XojFont regular = te->getTextElement()->getFont();
    // A plain font tag older than the bold one has the lower priority in the buffer
    type("r");
    te->setFont(regular);
    type(" ");
    te->setBold(true);
    type("ab");

    TextEditorTestPeer::placeCursor(te.get(), 3);
    ASSERT_TRUE(te->isCurrentBold());
    te->setBold(false);
    type("x");

    ASSERT_EQ(te->getTextElement()->getText(), "r axb");
    const XojFont typed = te->getTextElement()->getFontAtByteOffset(3);
    EXPECT_FALSE(Text::isBold(typed)) << typed.asString();
    EXPECT_TRUE(Text::isBold(te->getTextElement()->getFontAtByteOffset(2)));
    EXPECT_TRUE(Text::isBold(te->getTextElement()->getFontAtByteOffset(4)));
}
