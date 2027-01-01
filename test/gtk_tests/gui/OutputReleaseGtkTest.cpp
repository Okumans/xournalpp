/*
 * Xournal++
 *
 * Every output of the document gets the selected elements and the text being typed, and the user can go on
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <optional>
#include <string>

#include <gtest/gtest.h>
#include <gtk/gtk.h>
#include <zip.h>

#include "../TextEditorTestPeer.h"
#include "../control/ExportStart.h"
#include "../control/ToolFixture.h"
#include "../plugin/LuaApiFixture.h"
#include "control/UndoRedoController.h"
#include "control/files/DocumentSaver.h"
#include "control/tools/EditSelection.h"
#include "control/tools/TextEditor.h"
#include "model/Text.h"
#include "undo/UndoRedoHandler.h"

namespace {

class OutputReleaseTest: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override { ToolFixture::setUp(); }
    void TearDown() override {
        if (control) {
            control->cancelPrintSession();
        }
        ToolFixture::tearDown();
    }

    void selectAStroke() {
        Stroke* stroke = addStroke(100);
        onLayer = elementCount();
        auto selection = SelectionFactory::createFromElementOnActiveLayer(control.get(), page, view, stroke);
        xournal->setSelection(selection.release());
        ASSERT_EQ(elementCount(), onLayer);
    }

    void expectStillSelected() {
        ASSERT_NE(xournal->getSelection(), nullptr);
        EXPECT_EQ(xournal->getSelection()->getElementsView().size(), 1U);
        EXPECT_EQ(elementCount(), onLayer);
    }

    /// @return the saved XML
    std::string save() {
        const fs::path file = fs::path(g_get_tmp_dir()) / "xoj-output-release.xopp";
        xoj::test::editDocument(*control, [&] { control->getDocument()->setFilepath(file); });
        const auto saved = std::make_shared<std::optional<bool>>();
        control->getDocumentSaver().save([saved](bool ok) { *saved = ok; });
        const gint64 end = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
        while (!saved->has_value() && g_get_monotonic_time() < end) {
            g_main_context_iteration(nullptr, false);
        }
        EXPECT_EQ(*saved, std::optional<bool>(true));
        std::string xml;
        // (A container, as the document has a PDF)
        if (zip_t* zip = zip_open(file.string().c_str(), ZIP_RDONLY, nullptr)) {
            zip_stat_t stat;
            if (zip_stat(zip, "content.xml", 0, &stat) == 0) {
                xml.resize(stat.size);
                zip_file_t* content = zip_fopen(zip, "content.xml", 0);
                EXPECT_EQ(zip_fread(content, xml.data(), stat.size), static_cast<zip_int64_t>(stat.size));
                zip_fclose(content);
            }
            zip_discard(zip);
        }
        fs::remove(file);
        return xml;
    }

    size_t onLayer = 0;
};

TEST_F(OutputReleaseTest, PrintKeepsTheSelection) {
    selectAStroke();
    control->print();
    expectStillSelected();
}

TEST_F(OutputReleaseTest, PrintSelectedPagesKeepsTheSelection) {
    selectAStroke();
    control->printSelectedPages();
    expectStillSelected();
}

TEST_F(OutputReleaseTest, PrintCommitsTheTextBeingTypedAndKeepsTheEditorOpen) {
    view->startText(100, 300);
    TextEditor* editor = control->getTextEditor();
    ASSERT_NE(editor, nullptr);
    TextEditorTestPeer::commitString(editor, "typed");
    const size_t before = elementCount();
    control->print();
    EXPECT_EQ(control->getTextEditor(), editor);
    ASSERT_EQ(elementCount(), before + 1);
    const auto* committed = dynamic_cast<const Text*>(page->getSelectedLayer()->getElementsView().back());
    ASSERT_NE(committed, nullptr);
    EXPECT_EQ(committed->getText(), "typed");
}

TEST_F(OutputReleaseTest, SavingKeepsTheSelection) {
    selectAStroke();
    const std::string xml = save();
    EXPECT_NE(xml.find("<stroke"), std::string::npos);
    expectStillSelected();
    EXPECT_FALSE(control->getUndoRedoHandler()->isChanged());
}

// A drag which goes on is not in the file, and nothing is left half done
TEST_F(OutputReleaseTest, SavingDuringADragSavesTheElementsWhereTheyWere) {
    selectAStroke();
    const std::string before = save();
    EditSelection* selection = xournal->getSelection();
    ASSERT_NE(selection, nullptr);
    const auto box = selection->getElementsView().front()->getBoundingBox();
    selection->mouseDown(CURSOR_SELECTION_MOVE, 110, 100);
    selection->mouseMove(210, 200, false, false);
    EXPECT_EQ(save(), before);
    expectStillSelected();
    ASSERT_NE(xournal->getSelection(), nullptr);
    EXPECT_FALSE(xournal->getSelection()->isMoving());
    xournal->getSelection()->mouseUp();
    EXPECT_EQ(xournal->getSelection()->getElementsView().front()->getBoundingBox(), box);
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
}

TEST_F(OutputReleaseTest, SavingWritesTheTextBeingTyped) {
    view->startText(100, 300);
    ASSERT_NE(control->getTextEditor(), nullptr);
    TextEditorTestPeer::commitString(control->getTextEditor(), "typed");
    EXPECT_NE(save().find(">typed<"), std::string::npos);
    EXPECT_EQ(control->getTextEditor(), nullptr);
    EXPECT_FALSE(control->getUndoRedoHandler()->isChanged());
    UndoRedoController::undo(control.get());
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo()) << "one step";
}

// The user can select between the dialog and the job
TEST_F(OutputReleaseTest, AnExportJobKeepsTheSelection) {
    selectAStroke();
    xoj::test::startPdfExport(control.get(), fs::path(g_get_tmp_dir()) / "xoj-output-release.pdf");
    expectStillSelected();
    while (control->getExports().isRunning()) {
        g_main_context_iteration(nullptr, TRUE);
    }
}

#ifdef ENABLE_PLUGINS
TEST_F(OutputReleaseTest, LuaExportKeepsTheSelection) {
    selectAStroke();
    const fs::path out = fs::path(g_get_tmp_dir()) / "xoj-output-release-lua.pdf";
    TestPlugin plugin(control.get(), "function run() app.export{ outputFile = [==[" + out.string() + "]==] } end");
    ASSERT_TRUE(plugin.call("run"));
    pump();
    expectStillSelected();
    fs::remove(out);
}
#endif

}  // namespace
