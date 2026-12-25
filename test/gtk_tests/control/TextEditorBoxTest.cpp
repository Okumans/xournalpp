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
#include "control/ToolHandler.h"
#include "control/UndoRedoController.h"
#include "control/settings/Settings.h"
#include "control/tools/TextEditor.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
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
