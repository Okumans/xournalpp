/*
 * Xournal++
 *
 * Text which is being typed is part of the work: an autosave and the emergency save after a crash write it without
 * touching the editor, an output (print, export) gets it as an ordinary undo step while the editor stays open
 *
 * @license GNU GPLv2 or later
 */

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <adwaita.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../TextEditorTestPeer.h"
#include "control/CrashHandler.h"
#include "control/OutputSource.h"
#include "control/ToolHandler.h"
#include "control/UndoRedoController.h"
#include "control/files/Autosave.h"
#include "control/files/DocumentCloser.h"
#include "control/jobs/AutosaveJob.h"
#include "control/pages/PageController.h"
#include "control/tools/TextEditor.h"
#include "control/xojfile/LoadHandler.h"
#include "model/DocumentWrite.h"
#include "model/Shape.h"
#include "model/Text.h"
#include "undo/UndoRedoHandler.h"
#include "util/raii/GObjectSPtr.h"

#include "ToolFixture.h"

namespace {

using Texts = std::vector<std::string>;

/// The texts of the first page, in the order of the layer. A shape is "[label]"
Texts textsOf(const Document& doc) {
    Texts res;
    for (const Element* e: doc.getPage(0)->getSelectedLayer()->getElementsView()) {
        if (const auto* text = dynamic_cast<const Text*>(e)) {
            res.push_back(text->getText());
        } else if (const auto* shape = dynamic_cast<const Shape*>(e)) {
            res.push_back("[" + (shape->getLabel() ? shape->getLabel()->getText() : "") + "]");
        }
    }
    return res;
}

std::vector<AdwMessageDialog*> visibleDialogs() {
    std::vector<AdwMessageDialog*> found;
    GList* list = gtk_window_list_toplevels();
    for (GList* l = list; l; l = l->next) {
        if (ADW_IS_MESSAGE_DIALOG(l->data) && gtk_widget_get_visible(GTK_WIDGET(l->data))) {
            found.push_back(ADW_MESSAGE_DIALOG(l->data));
        }
    }
    g_list_free(list);
    return found;
}

class OpenTextGtk: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
        static int dirCounter = 0;
        dir = fs::temp_directory_path() / ("xoj-open-text-" + std::to_string(++dirCounter));
        fs::remove_all(dir);
        fs::create_directories(dir);
        control->getDocument()->lock();
        control->getDocument()->setFilepath(dir / "doc.xopp");
        control->getDocument()->unlock();
        addText("below", 100);
        middle = addText("middle", 200);
        addText("above", 300);
        choose(TOOL_TEXT);
        ASSERT_FALSE(history().isChanged());
    }
    void TearDown() override {
        for (AdwMessageDialog* d: visibleDialogs()) {
            gtk_window_destroy(GTK_WINDOW(d));
        }
        if (control) {
            tearDown();
            std::error_code ec;
            fs::remove_all(dir, ec);
        }
    }

    UndoRedoHandler& history() { return *control->getUndoRedoHandler(); }
    TextEditor* editor() { return control->getTextEditor(); }

    Text* addText(const char* content, double y) {
        auto text = std::make_unique<Text>();
        text->setText(content);
        text->move(100, y);
        Text* ptr = text.get();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(text)); });
        page->firePageChanged();
        return ptr;
    }

    Shape* addShape(const char* label, double y) {
        auto shape = Shape::makeClosed(ShapeKind::Rectangle, {{300, y}, 160, 40}, Colors::black, {});
        if (label) {
            auto text = std::make_unique<Text>();
            text->setText(label);
            text->setAlignment(TextAlignment::CENTER);
            shape->setLabel(std::move(text));
        }
        Shape* ptr = shape.get();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(shape)); });
        page->firePageChanged();
        return ptr;
    }

    void openNew() {
        view->startText(100, 500);
        pump();
        ASSERT_NE(editor(), nullptr);
        ASSERT_TRUE(editor()->bufferEmpty());
    }
    void openMiddle() {
        view->startText(middle->getOrigin().x + 5, middle->getOrigin().y + 5);
        pump();
        ASSERT_NE(editor(), nullptr);
        ASSERT_FALSE(editor()->bufferEmpty());
        TextEditorTestPeer::moveCursorToEnd(editor());
    }
    void openLabel(Shape* shape) {
        choose(TOOL_SELECT_RECT);
        ASSERT_TRUE(view->startShapeLabel(shape->getElementId(), 300, shape->getFrame().centre.y));
        pump();
        ASSERT_NE(editor(), nullptr);
        TextEditorTestPeer::moveCursorToEnd(editor());
    }
    void type(const char* text) { TextEditorTestPeer::commitString(editor(), text); }
    void clear() {
        TextEditorTestPeer::selectAll(editor());
        TextEditorTestPeer::backspace(editor());
        ASSERT_TRUE(editor()->bufferEmpty());
    }
    void close() {
        xournal->endTextAllPages();
        pump();
    }

    Texts textsNow() const { return textsOf(*control->getDocument()); }

    std::unique_ptr<Document> load(const fs::path& file) {
        std::vector<std::string> errors;
        LoadHandler loader(&errors);
        auto doc = loader.loadDocument(file);
        EXPECT_TRUE(errors.empty()) << errors.front();
        return doc;
    }
    std::unique_ptr<Document> autosaved() {
        auto* job = new AutosaveJob(control->getAutosave());
        job->run();
        job->unref();
        // Read before pump(): Control::autosaveFinished() deletes the file when the document is unchanged
        auto doc = load(dir / ".doc.autosave.xopp");
        pump();
        return doc;
    }
    std::unique_ptr<Document> emergencySaved() {
        const fs::path file = Util::getConfigFile("emergencysave.xopp");
        fs::remove(file);
        setEmergencyDocument(control->getDocument());
        emergencySave();
        setEmergencyDocument(nullptr);
        auto doc = load(file);
        fs::remove(file);
        return doc;
    }

    /// Both kinds of a save behind the user's back have these texts, and nothing shows that they took place
    void expectSavedUnnoticed(const Texts& expected) {
        const TextEditor* before = editor();
        const auto undo = history().undoDescription();
        const bool canUndo = history().canUndo();
        const bool canUndoTyping = before->canUndoTextEdit();
        const auto state = history().captureState();
        const Texts texts = textsNow();

        EXPECT_EQ(textsOf(*autosaved()), expected);
        EXPECT_EQ(textsOf(*emergencySaved()), expected);

        EXPECT_EQ(editor(), before);
        EXPECT_EQ(before->canUndoTextEdit(), canUndoTyping);
        EXPECT_EQ(history().canUndo(), canUndo);
        EXPECT_EQ(history().undoDescription(), undo);
        EXPECT_EQ(history().captureState(), state);
        EXPECT_EQ(textsNow(), texts);
    }

    bool titleSaysChanged() {
        return std::string(gtk_window_get_title(control->getGtkWindow())).find('*') != std::string::npos;
    }

    fs::path dir;
    Text* middle = nullptr;
};

const Texts UNTOUCHED = {"below", "middle", "above"};

TEST_F(OpenTextGtk, aNewTextIsSavedWhileItIsTyped) {
    openNew();
    expectSavedUnnoticed(UNTOUCHED);
    type("new");
    expectSavedUnnoticed({"below", "middle", "above", "new"});
    type(" words");
    expectSavedUnnoticed({"below", "middle", "above", "new words"});
    clear();
    expectSavedUnnoticed(UNTOUCHED);
}

TEST_F(OpenTextGtk, aChangedTextIsSavedInItsPlace) {
    openMiddle();
    expectSavedUnnoticed(UNTOUCHED);
    type(" changed");
    expectSavedUnnoticed({"below", "middle changed", "above"});
    editor()->undoTextEdit();
    expectSavedUnnoticed(UNTOUCHED);
}

TEST_F(OpenTextGtk, aFormattedTextIsSavedAsItLooks) {
    openMiddle();
    editor()->setColor(Colors::red);
    ASSERT_TRUE(history().isChanged());
    const auto doc = autosaved();
    const auto* saved = dynamic_cast<const Text*>(doc->getPage(0)->getSelectedLayer()->getElementsView()[1]);
    ASSERT_NE(saved, nullptr);
    EXPECT_EQ(saved->getColor(), editor()->getTextElement()->getColor());
    EXPECT_NE(saved->getColor(), middle->getColor());
}

TEST_F(OpenTextGtk, anEmptiedTextIsLeftOut) {
    openMiddle();
    clear();
    expectSavedUnnoticed({"below", "above"});
}

TEST_F(OpenTextGtk, theLabelOfAShapeIsSavedWhileItIsTyped) {
    Shape* empty = addShape(nullptr, 400);
    Shape* labelled = addShape("old", 500);
    openLabel(empty);
    expectSavedUnnoticed({"below", "middle", "above", "[]", "[old]"});
    type("first");
    expectSavedUnnoticed({"below", "middle", "above", "[first]", "[old]"});
    close();
    openLabel(labelled);
    type("er");
    expectSavedUnnoticed({"below", "middle", "above", "[first]", "[older]"});
    clear();
    expectSavedUnnoticed({"below", "middle", "above", "[first]", "[]"});
}

TEST_F(OpenTextGtk, aLabelWhichMakesItsShapeGrowIsSavedWithTheGrownShape) {
    Shape* shape = addShape(nullptr, 400);
    const double before = shape->getFrame().height;
    openLabel(shape);
    type("one\ntwo\nthree\nfour\nfive\nsix");
    for (const auto& doc: {autosaved(), emergencySaved()}) {
        const auto* saved = dynamic_cast<const Shape*>(doc->getPage(0)->getSelectedLayer()->getElementsView()[3]);
        ASSERT_NE(saved, nullptr);
        EXPECT_GT(saved->getFrame().height, before);
    }
    EXPECT_EQ(shape->getFrame().height, before);
}

TEST_F(OpenTextGtk, typingIsAnUnsavedChange) {
    openMiddle();
    EXPECT_FALSE(history().isChanged());
    EXPECT_FALSE(history().isChangedAutosave());
    EXPECT_FALSE(titleSaysChanged());

    type("!");
    EXPECT_TRUE(history().isChanged());
    EXPECT_TRUE(history().isChangedAutosave());
    EXPECT_TRUE(titleSaysChanged());

    autosaved();
    EXPECT_FALSE(history().isChangedAutosave()) << "nothing was typed since";
    EXPECT_TRUE(history().isChanged());

    TextEditorTestPeer::placeCursor(editor(), 1);
    EXPECT_FALSE(history().isChangedAutosave()) << "the cursor is not saved";
    type("?");
    EXPECT_TRUE(history().isChangedAutosave());

    while (editor()->undoTextEdit()) {}
    EXPECT_FALSE(history().isChanged()) << "the text is as it was opened";
    EXPECT_FALSE(titleSaysChanged());
    close();
    EXPECT_FALSE(history().isChanged());
    EXPECT_FALSE(history().canUndo());
}

TEST_F(OpenTextGtk, anEmptyNewTextIsNoChange) {
    openNew();
    type("x");
    EXPECT_TRUE(history().isChanged());
    clear();
    EXPECT_FALSE(history().isChanged());
    close();
    EXPECT_FALSE(history().isChanged());
}

TEST_F(OpenTextGtk, closingAsksToSaveWhenOnlyOpenTextChanged) {
    // Untouched open text closes without asking
    openMiddle();
    bool closedUntouched = false;
    control->getDocumentCloser().close([&](bool ok) { closedUntouched = ok; }, /*allowDestroy=*/false, true);
    pump();
    EXPECT_TRUE(closedUntouched);
    EXPECT_TRUE(visibleDialogs().empty());

    // Changed open text asks to save
    openMiddle();
    type("!");
    bool closedChanged = true;
    control->getDocumentCloser().close([&](bool ok) { closedChanged = ok; }, /*allowDestroy=*/false, true);
    pump();
    ASSERT_EQ(visibleDialogs().size(), 1U) << "closing must ask to save when only the open text changed";
    const xoj::util::GObjectSPtr<AdwMessageDialog> dialog(visibleDialogs().front(), xoj::util::ref);
    adw_message_dialog_response(dialog.get(), "3");  // Cancel
    gtk_window_destroy(GTK_WINDOW(dialog.get()));
    pump();
    EXPECT_FALSE(closedChanged);
}

TEST_F(OpenTextGtk, anOutputGetsTheTextAndTheEditorStaysOpen) {
    openNew();
    const TextEditor* before = editor();
    type("new");

    const auto first = control->handToOutput();
    EXPECT_EQ(textsOf(*first.document()), (Texts{"below", "middle", "above", "new"}));
    const auto* handed =
            dynamic_cast<const Text*>(first.document()->getPage(0)->getSelectedLayer()->getElementsView()[3]);
    ASSERT_NE(handed, nullptr);
    ASSERT_EQ(editor(), before);
    EXPECT_TRUE(history().canUndo());

    // Asked again, nothing is new
    const auto state = history().captureState();
    const auto second = control->handToOutput();
    EXPECT_EQ(textsOf(*second.document()), (Texts{"below", "middle", "above", "new"}));
    EXPECT_EQ(history().captureState(), state);
    expectSavedUnnoticed({"below", "middle", "above", "new"});

    type("er");
    EXPECT_NE(history().captureState(), state);
    expectSavedUnnoticed({"below", "middle", "above", "newer"});
    close();
    EXPECT_EQ(textsNow(), (Texts{"below", "middle", "above", "newer"}));

    history().undo();
    EXPECT_EQ(textsNow(), (Texts{"below", "middle", "above", "new"}));
    history().undo();
    EXPECT_EQ(textsNow(), UNTOUCHED);
    EXPECT_FALSE(history().canUndo());
    history().redo();
    history().redo();
    EXPECT_EQ(textsNow(), (Texts{"below", "middle", "above", "newer"}));
}

TEST_F(OpenTextGtk, anOutputOfAChangedOrEmptiedText) {
    openMiddle();
    (void)control->handToOutput();
    EXPECT_FALSE(history().canUndo()) << "nothing was changed";
    type(" changed");
    EXPECT_EQ(textsOf(*control->handToOutput().document()), (Texts{"below", "middle changed", "above"}));
    clear();
    EXPECT_EQ(textsOf(*control->handToOutput().document()), (Texts{"below", "above"}));
    ASSERT_NE(editor(), nullptr);
    type("again");
    EXPECT_EQ(textsOf(*control->handToOutput().document()), (Texts{"below", "above", "again"}));
    close();
    history().undo();
    EXPECT_EQ(textsNow(), (Texts{"below", "above"}));
    history().undo();
    EXPECT_EQ(textsNow(), (Texts{"below", "middle changed", "above"}));
    history().undo();
    EXPECT_EQ(textsNow(), UNTOUCHED);
    EXPECT_FALSE(history().canUndo());
}

TEST_F(OpenTextGtk, anOutputOfALabel) {
    Shape* shape = addShape("old", 400);
    openLabel(shape);
    type("er");
    EXPECT_EQ(textsOf(*control->handToOutput().document()), (Texts{"below", "middle", "above", "[older]"}));
    ASSERT_NE(editor(), nullptr);
    EXPECT_EQ(editor()->getLabelShape(), shape);
    EXPECT_EQ(editor()->getHiddenElement(), shape);
    const auto state = history().captureState();
    close();
    EXPECT_EQ(history().captureState(), state) << "nothing was typed since";
    history().undo();
    EXPECT_EQ(textsNow(), (Texts{"below", "middle", "above", "[old]"}));
    EXPECT_FALSE(history().canUndo());
}

// Ctrl+Z after printing: first what was typed since, then the text which was printed
TEST_F(OpenTextGtk, undoWalksBackOverAnOutput) {
    openNew();
    type("printed");
    (void)control->handToOutput();
    type(" more");
    auto undo = [&] {
        if (!editor() || !editor()->undoTextEdit()) {
            UndoRedoController::undo(control.get());
        }
        pump();
    };
    undo();
    ASSERT_NE(editor(), nullptr);
    EXPECT_EQ(editor()->getTextElement()->getText(), "printed");
    undo();
    EXPECT_EQ(editor(), nullptr);
    EXPECT_EQ(textsNow(), UNTOUCHED);
    EXPECT_FALSE(history().canUndo());
    UndoRedoController::redo(control.get());
    EXPECT_EQ(textsNow(), (Texts{"below", "middle", "above", "printed"}));
}

TEST_F(OpenTextGtk, theExportDialogLeavesTheEditorOpen) {
    openNew();
    type("new");
    control->exportAsPdf();
    pump();
    EXPECT_NE(editor(), nullptr);
    GList* list = gtk_window_list_toplevels();
    for (GList* l = list; l; l = l->next) {
        if (GTK_IS_FILE_CHOOSER(l->data)) {
            gtk_window_close(GTK_WINDOW(l->data));
        }
    }
    g_list_free(list);
    pump();
}

TEST_F(OpenTextGtk, theDuplicateOfAPageHasTheText) {
    openMiddle();
    type(" changed");
    control->getPageController().duplicatePages(control->getPageController().selectedPages());
    pump();
    ASSERT_EQ(control->getDocument()->getPageCount(), 2U);
    const Element* copy = control->getDocument()->getPage(1)->getSelectedLayer()->getElementsView()[1];
    EXPECT_EQ(dynamic_cast<const Text&>(*copy).getText(), "middle changed");
}

}  // namespace
