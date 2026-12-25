/*
 * Xournal++
 *
 * A text box in a real text editor: opening and closing it, the mouse, undo inside the editor, the wrap handle and
 * what an input method is told
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../TextEditorTestPeer.h"
#include "control/Control.h"
#include "control/OutputSource.h"
#include "control/ToolHandler.h"
#include "control/UndoRedoController.h"
#include "control/jobs/XournalScheduler.h"
#include "control/settings/Settings.h"
#include "control/tools/TextEditor.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/widgets/XournalWidget.h"
#include "model/Layer.h"
#include "model/LinkTarget.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"
#include "util/Color.h"
#include "util/matrix/RectangleMultiply.h"

#include "TempDir.h"

namespace {
constexpr Color YELLOW{0x80ffe066U};

void pump() {
    while (g_main_context_iteration(nullptr, false)) {}
}

class TextEditorBoxTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.TextEditorBoxTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));
        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        window->show(nullptr);
        pump();
        control->getToolHandler()->setTextHighlightColor(YELLOW);
    }

    void TearDown() override {
        te.reset();
        window.reset();
        pump();
        control.reset();
        g_clear_object(&app);
        pump();
    }

    void open(double x, double y) {
        te.reset();
        te = std::make_unique<TextEditor>(control.get(), control->getCurrentPage(), window->getXournal()->getWidget(),
                                          x, y);
        pump();
    }
    void close() {
        te.reset();
        pump();
    }
    void type(const char* text) { TextEditorTestPeer::commitString(te.get(), text); }
    void select(int from, int to) {
        GtkTextIter a, b;
        gtk_text_buffer_get_iter_at_offset(TextEditorTestPeer::buffer(te.get()), &a, from);
        gtk_text_buffer_get_iter_at_offset(TextEditorTestPeer::buffer(te.get()), &b, to);
        gtk_text_buffer_select_range(TextEditorTestPeer::buffer(te.get()), &b, &a);
    }

    Layer* layer() { return control->getCurrentPage()->getSelectedLayer(); }
    /// The first element of the layer, which is the text box of makeText()
    Text* text() {
        const auto& elements = layer()->getElements();
        return elements.empty() ? nullptr : dynamic_cast<Text*>(elements.front().get());
    }
    /// A text box at (100, 100), closed
    void makeText(const char* content) {
        open(100, 100);
        type(content);
        close();
    }
    /// Opens the box of makeText() by clicking into it
    void openText() {
        const auto box = text()->getBoundingBox();
        open(box.x + std::min(2.0, box.width / 2), box.y + std::min(2.0, box.height / 2));
        ASSERT_EQ(te->getTextElement()->getText(), text()->getText());
    }

    /// The box of the visual line `line` of the edited text, in text coordinates
    xoj::util::Rectangle<double> lineBox(int line) {
        PangoLayoutIter* iter = pango_layout_get_iter(te->getUpToDateLayout());
        for (int i = 0; i < line; i++) {
            pango_layout_iter_next_line(iter);
        }
        PangoRectangle r;
        pango_layout_iter_get_line_extents(iter, nullptr, &r);
        pango_layout_iter_free(iter);
        const double s = PANGO_SCALE;
        return {r.x / s, r.y / s, r.width / s, r.height / s};
    }
    /// Presses at a point given in text coordinates, and returns the cursor's character offset
    int click(double x, double y) {
        const auto p = te->getTextElement()->getTransformation() * xoj::util::Point<double>(x, y);
        te->mousePressed(p.x, p.y);
        te->mouseReleased();
        return TextEditorTestPeer::cursorOffset(te.get());
    }
    double middle(int line) { return lineBox(line).y + lineBox(line).height / 2; }
    double leftOf(int line) { return lineBox(line).x - 20; }
    double rightOf(int line) { return lineBox(line).x + lineBox(line).width + 20; }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
    std::unique_ptr<TextEditor> te;
};
}  // namespace

TEST_F(TextEditorBoxTest, ATextEmptiedAndRestoredByUndoIsNotStillBeingEdited) {
    makeText("abc");
    openText();
    TextEditorTestPeer::selectAll(te.get());
    TextEditorTestPeer::backspace(te.get());
    close();
    ASSERT_EQ(text(), nullptr);

    UndoRedoController::undo(control.get());
    ASSERT_NE(text(), nullptr);
    EXPECT_FALSE(text()->isInEditing()) << "the text is in the layer but is not drawn";
    EXPECT_EQ(text()->getText(), "abc");
}

TEST_F(TextEditorBoxTest, ACopyOfATextWhichIsBeingEditedIsNotEdited) {
    makeText("abc");
    openText();
    ASSERT_TRUE(text()->isInEditing());
    EXPECT_FALSE(text()->cloneText()->isInEditing());
    // What an export or a print works on: it would leave the text out
    const auto copy = control->getCurrentPage()->copyForOutput();
    const auto* copied = dynamic_cast<const Text*>(copy->getSelectedLayer()->getElements().front().get());
    ASSERT_NE(copied, nullptr);
    EXPECT_FALSE(copied->isInEditing());
}

TEST_F(TextEditorBoxTest, ClicksBesideAndOutsideTheLines) {
    open(100, 100);
    type("ab\nsecond much longer line\nlast");
    const int end = gtk_text_buffer_get_char_count(TextEditorTestPeer::buffer(te.get()));
    const int secondStart = 3;
    const int secondEnd = 26;
    const int lastStart = 27;

    EXPECT_EQ(click(rightOf(0), middle(0)), 2);
    EXPECT_EQ(click(rightOf(1), middle(1)), secondEnd);
    EXPECT_EQ(click(leftOf(1), middle(1)), secondStart);
    EXPECT_EQ(click(leftOf(2), middle(2)), lastStart);
    // Above the first and below the last line the column still counts
    EXPECT_EQ(click(rightOf(0), -30), 2);
    EXPECT_EQ(click(leftOf(0), -30), 0);
    EXPECT_EQ(click(rightOf(2), lineBox(2).y + lineBox(2).height + 30), end);
    EXPECT_EQ(click(leftOf(2), lineBox(2).y + lineBox(2).height + 30), lastStart);

    // Dragging past the end of a shorter line selects up to there, not the rest of the text
    const auto from = te->getTextElement()->getTransformation() * xoj::util::Point<double>(leftOf(0), middle(0));
    const auto to = te->getTextElement()->getTransformation() * xoj::util::Point<double>(rightOf(1), middle(1));
    te->mousePressed(from.x, from.y);
    te->mouseMoved(to.x, to.y);
    te->mouseReleased();
    GtkTextIter a, b;
    ASSERT_TRUE(gtk_text_buffer_get_selection_bounds(TextEditorTestPeer::buffer(te.get()), &a, &b));
    EXPECT_EQ(gtk_text_iter_get_offset(&a), 0);
    EXPECT_EQ(gtk_text_iter_get_offset(&b), secondEnd);
}

TEST_F(TextEditorBoxTest, ClicksBesideRightToLeftLines) {
    open(100, 100);
    type("\u05e9\u05dc\u05d5\u05dd\n\u05e9\u05dc\u05d5\u05dd \u05e2\u05d5\u05dc\u05dd \u05d0\u05e8\u05d5\u05da "
         "\u05de\u05d0\u05d5\u05d3");
    ASSERT_GT(lineBox(1).width, lineBox(0).width);
    // Right of the line is its beginning, left of it its end
    EXPECT_EQ(click(rightOf(0), middle(0)), 0);
    EXPECT_EQ(click(leftOf(0), middle(0)), 4);
    EXPECT_EQ(click(rightOf(1), middle(1)), 5);
    EXPECT_EQ(click(leftOf(1), middle(1)), gtk_text_buffer_get_char_count(TextEditorTestPeer::buffer(te.get())));
}

TEST_F(TextEditorBoxTest, ClicksBesideAWrappedLineStayOnIt) {
    open(100, 100);
    type("aaaa bbbb");
    te->getTextElement()->setWrap(te->getTextElement()->getNaturalSize().width);
    type(" cccc dddd");
    close();
    openText();
    ASSERT_EQ(pango_layout_get_line_count(te->getUpToDateLayout()), 2);

    // "aaaa bbbb " and "cccc dddd": behind the last word, before the space the line wraps at
    EXPECT_EQ(click(rightOf(0), middle(0)), 9);
    EXPECT_EQ(click(leftOf(0), middle(0)), 0);
    EXPECT_EQ(click(leftOf(1), middle(1)), 10);
    EXPECT_EQ(click(rightOf(1), middle(1)), 19);
}

TEST_F(TextEditorBoxTest, ATextClosedUnchangedAddsNoUndoStep) {
    makeText("one two three\nfour");
    openText();
    select(0, 3);
    te->setBold(true);
    te->setColor(Color(0xffff0000U));
    select(4, 7);
    te->setHighlight(YELLOW);
    te->setLink(8, 13, std::make_shared<UrlTarget>("https://example.org"));
    te->setAlignment(TextAlignment::CENTER);
    te->setJustify(true);
    close();
    // Something to redo, which a needless undo step would drop
    open(300, 400);
    type("other");
    close();
    UndoRedoController::undo(control.get());
    auto* undo = control->getUndoRedoHandler();
    ASSERT_TRUE(undo->canRedo());
    const auto step = undo->undoDescription();
    const Text* before = text();

    openText();
    close();
    EXPECT_TRUE(undo->canRedo());
    EXPECT_EQ(undo->undoDescription(), step);
    EXPECT_EQ(text(), before);
    EXPECT_FALSE(text()->isInEditing());

    // Changed and changed back is unchanged too
    openText();
    TextEditorTestPeer::moveCursorToEnd(te.get());
    type("x");
    TextEditorTestPeer::backspace(te.get());
    select(0, 2);
    close();
    EXPECT_TRUE(undo->canRedo());
    EXPECT_EQ(undo->undoDescription(), step);
    EXPECT_FALSE(text()->isInEditing());
}

TEST_F(TextEditorBoxTest, EveryKindOfChangeAddsAnUndoStep) {
    makeText("one two three four five six seven");
    open(300, 400);
    type("other");
    close();
    UndoRedoController::undo(control.get());
    auto* undo = control->getUndoRedoHandler();

    const std::vector<std::pair<const char*, std::function<void()>>> changes = {
            {"text", [&] { type("x"); }},
            {"bold run",
             [&] {
                 select(0, 3);
                 te->setBold(true);
             }},
            {"colour run",
             [&] {
                 select(0, 3);
                 te->setColor(Color(0xff00ff00U));
             }},
            {"highlight",
             [&] {
                 select(0, 3);
                 te->setHighlight(YELLOW);
             }},
            {"link", [&] { te->setLink(0, 3, std::make_shared<UrlTarget>("https://example.org")); }},
            {"base font", [&] { te->setFont(XojFont("Sans", 20)); }},
            {"base colour", [&] { te->setColor(Color(0xff0000ffU)); }},
            {"alignment", [&] { te->setAlignment(TextAlignment::RIGHT); }},
            {"justify", [&] { te->setJustify(true); }},
            {"wrap width", [&] { ASSERT_TRUE(TextEditorTestPeer::clickWrapHandle(te.get())); }},
            {"position", [&] { te->getTextElement()->move(3, 0); }},
    };
    for (const auto& [name, change]: changes) {
        SCOPED_TRACE(name);
        ASSERT_TRUE(undo->canRedo());
        openText();
        change();
        close();
        EXPECT_FALSE(undo->canRedo()) << "no undo step";
        EXPECT_FALSE(text()->isInEditing());
        UndoRedoController::undo(control.get());
    }
}

TEST_F(TextEditorBoxTest, UndoInTheEditorRestoresTheLayout) {
    open(100, 100);
    type("one two three\nx");
    PangoLayout* layout = nullptr;
    const auto fontSize = [&] {
        layout = te->getUpToDateLayout();
        return pango_font_description_get_size(pango_layout_get_font_description(layout)) /
               static_cast<double>(PANGO_SCALE);
    };
    const double size = fontSize();

    te->setAlignment(TextAlignment::CENTER);
    ASSERT_TRUE(te->undoTextEdit());
    EXPECT_EQ(pango_layout_get_alignment(te->getUpToDateLayout()), PANGO_ALIGN_LEFT);
    ASSERT_TRUE(te->redoTextEdit());
    EXPECT_EQ(pango_layout_get_alignment(te->getUpToDateLayout()), PANGO_ALIGN_CENTER);

    te->setJustify(true);
    ASSERT_TRUE(te->undoTextEdit());
    EXPECT_FALSE(pango_layout_get_justify(te->getUpToDateLayout()));

    te->setFont(XojFont("Sans", 40));
    ASSERT_DOUBLE_EQ(fontSize(), 40);
    ASSERT_TRUE(te->undoTextEdit());
    EXPECT_DOUBLE_EQ(fontSize(), size);

    ASSERT_TRUE(TextEditorTestPeer::clickWrapHandle(te.get()));
    ASSERT_GT(pango_layout_get_width(te->getUpToDateLayout()), 0);
    ASSERT_TRUE(te->undoTextEdit());
    EXPECT_EQ(pango_layout_get_width(te->getUpToDateLayout()), -1);
}

TEST_F(TextEditorBoxTest, ClickingTheWrapHandleOfATransformedTextKeepsItsLines) {
    struct Case {
        const char* name;
        double scale;
        double angle;
    };
    for (const auto& c: {Case{"half size", 0.5, 0}, Case{"double size", 2, 0}, Case{"rotated", 1, 0.5}}) {
        SCOPED_TRACE(c.name);
        makeText("one two three four\nfive");
        const auto origin = text()->getOrigin();
        text()->scale(origin.x, origin.y, c.scale, c.scale, 0, false);
        text()->rotate(origin.x, origin.y, c.angle);
        openText();
        const double width = te->getTextElement()->getNaturalSize().width;
        ASSERT_TRUE(TextEditorTestPeer::clickWrapHandle(te.get()));
        EXPECT_NEAR(te->getTextElement()->getWrap(), width, 0.01);
        EXPECT_EQ(pango_layout_get_line_count(te->getUpToDateLayout()), 2);
        close();
        UndoRedoController::undo(control.get());  // the wrap width
        UndoRedoController::undo(control.get());  // the text
        ASSERT_EQ(text(), nullptr);
    }
}

TEST_F(TextEditorBoxTest, PastingBeyondThePageWrapsAtItsEdgeInTheTextsOwnScale) {
    const double pageWidth = control->getCurrentPage()->getWidth();
    std::string words;
    for (int i = 0; i < 200; i++) {
        words += "word ";
    }
    for (double scale: {0.5, 2.0}) {
        SCOPED_TRACE(scale);
        makeText("a ");
        const auto origin = text()->getOrigin();
        text()->scale(origin.x, origin.y, scale, scale, 0, false);
        openText();
        TextEditorTestPeer::moveCursorToEnd(te.get());
        TextEditorTestPeer::insertPasted(te.get(), words.c_str());
        const auto& box = te->getContentBoundingBox();
        EXPECT_LE(box.maxX, pageWidth + 0.5);
        EXPECT_GT(box.maxX, pageWidth - 40 * scale) << "wrapped far before the edge";
        close();
        UndoRedoController::undo(control.get());  // the paste
        UndoRedoController::undo(control.get());  // the text
        ASSERT_EQ(text(), nullptr);
    }
}

TEST_F(TextEditorBoxTest, AnInputMethodGetsTheLineOfTheCursor) {
    open(100, 100);
    type("ab\ncd");
    for (const auto& [offset, line, cursor]:
         std::vector<std::tuple<int, std::string, int>>{{2, "ab", 2}, {1, "ab", 1}, {3, "cd", 0}, {5, "cd", 2}}) {
        SCOPED_TRACE(offset);
        TextEditorTestPeer::placeCursor(te.get(), offset);
        const auto surrounding = TextEditorTestPeer::surroundingText(te.get());
        EXPECT_EQ(surrounding.first, line);
        EXPECT_EQ(surrounding.second, cursor);
    }
}

TEST_F(TextEditorBoxTest, MousePressResetsInputMethodAndClosingCommitsComposition) {
    auto pressAndRelease = [](TextEditor* editor, guint keyval, GdkModifierType state = GdkModifierType(0)) {
        const bool handled = TextEditorTestPeer::filterKey(editor, keyval, state, true);
        TextEditorTestPeer::filterKey(editor, keyval, state, false);
        return handled;
    };
    auto startHexCompose = [&](TextEditor* editor) {
        const auto cs = GdkModifierType(GDK_CONTROL_MASK | GDK_SHIFT_MASK);
        ASSERT_TRUE(pressAndRelease(editor, GDK_KEY_U, cs));
        TextEditorTestPeer::filterKey(editor, GDK_KEY_Shift_L, cs, false);
        TextEditorTestPeer::filterKey(editor, GDK_KEY_Control_L, GDK_CONTROL_MASK, false);
        ASSERT_TRUE(pressAndRelease(editor, GDK_KEY_e));
        ASSERT_TRUE(pressAndRelease(editor, GDK_KEY_9));
        ASSERT_EQ(TextEditorTestPeer::preedit(editor), "ue9");
    };

    // 1. Mouse press inside the editor resets the open composition before placing the cursor
    open(100, 100);
    type("ab");
    startHexCompose(te.get());
    click(leftOf(0), middle(0));
    EXPECT_EQ(TextEditorTestPeer::preedit(te.get()), "") << "preedit must not stay open after a mouse click";
    EXPECT_EQ(TextEditorTestPeer::cursorOffset(te.get()), 0);
    // Typing after the click goes to the clicked position, not into the old hex composition
    ASSERT_TRUE(pressAndRelease(te.get(), GDK_KEY_c));
    ASSERT_TRUE(pressAndRelease(te.get(), GDK_KEY_d));
    EXPECT_EQ(TextEditorTestPeer::preedit(te.get()), "");
    close();
    ASSERT_NE(text(), nullptr);
    EXPECT_EQ(text()->getText(), "cdab");
    UndoRedoController::undo(control.get());
    ASSERT_EQ(text(), nullptr);

    // 2. Closing the editor (click away / endTextAllPages) commits an open composition instead of losing it
    open(100, 100);
    type("ab");
    startHexCompose(te.get());
    close();
    ASSERT_NE(text(), nullptr);
    EXPECT_EQ(text()->getText(), "ab\xC3\xA9");
    UndoRedoController::undo(control.get());
    ASSERT_EQ(text(), nullptr);

    // 3. Tool change (including switching from a box holding only preedit to selection tool) commits composition
    auto* pv = window->getXournal()->getViewFor(0);
    ASSERT_NE(pv, nullptr);
    control->selectTool(TOOL_TEXT);
    pv->startText(100, 100);
    ASSERT_NE(control->getTextEditor(), nullptr);
    TextEditorTestPeer::commitString(control->getTextEditor(), "ab");
    startHexCompose(control->getTextEditor());
    control->selectTool(TOOL_PEN);
    pump();
    ASSERT_EQ(control->getTextEditor(), nullptr);
    ASSERT_NE(text(), nullptr);
    EXPECT_EQ(text()->getText(), "ab\xC3\xA9");
    UndoRedoController::undo(control.get());
    ASSERT_EQ(text(), nullptr);

    // Switching to selection tool when the ONLY content is an open composition keeps it and selects it
    control->selectTool(TOOL_TEXT);
    pv->startText(100, 100);
    ASSERT_NE(control->getTextEditor(), nullptr);
    startHexCompose(control->getTextEditor());
    control->selectTool(TOOL_SELECT_RECT);
    pump();
    ASSERT_EQ(control->getTextEditor(), nullptr);
    ASSERT_NE(window->getXournal()->getSelection(), nullptr);
    control->clearSelection();
    ASSERT_NE(text(), nullptr);
    EXPECT_EQ(text()->getText(), "\xC3\xA9");
    UndoRedoController::undo(control.get());
    ASSERT_EQ(text(), nullptr);

    // 4. Print / handToOutput commits open composition while keeping the editor open (B4)
    control->selectTool(TOOL_TEXT);
    pv->startText(100, 100);
    ASSERT_NE(control->getTextEditor(), nullptr);
    TextEditorTestPeer::commitString(control->getTextEditor(), "ab");
    startHexCompose(control->getTextEditor());
    const OutputSource out = control->handToOutput();
    pump();
    ASSERT_NE(control->getTextEditor(), nullptr);
    ASSERT_NE(text(), nullptr);
    EXPECT_EQ(text()->getText(), "ab\xC3\xA9");
    ASSERT_EQ(out.document()->getPage(0)->getSelectedLayer()->getElements().size(), 1U);
    const auto* printed =
            dynamic_cast<const Text*>(out.document()->getPage(0)->getSelectedLayer()->getElements()[0].get());
    ASSERT_NE(printed, nullptr);
    EXPECT_EQ(printed->getText(), "ab\xC3\xA9");
    control->clearSelectionEndText();
    UndoRedoController::undo(control.get());
    ASSERT_EQ(text(), nullptr);

    // 5. Save closes editor and commits open composition
    xoj::test::TempDir tmpDir;
    const fs::path saveFile = tmpDir / "im-save.xopp";
    control->getDocument()->setFilepath(saveFile);
    control->getScheduler()->start();
    control->selectTool(TOOL_TEXT);
    pv->startText(100, 100);
    ASSERT_NE(control->getTextEditor(), nullptr);
    TextEditorTestPeer::commitString(control->getTextEditor(), "ab");
    startHexCompose(control->getTextEditor());
    bool saved = false;
    control->save([&](bool ok) { saved = ok; });
    const gint64 deadline = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
    while (!saved && g_get_monotonic_time() < deadline) {
        pump();
        g_usleep(5000);
    }
    control->getScheduler()->stop();
    pump();
    EXPECT_TRUE(saved);
    ASSERT_EQ(control->getTextEditor(), nullptr);
    ASSERT_NE(text(), nullptr);
    EXPECT_EQ(text()->getText(), "ab\xC3\xA9");
}
