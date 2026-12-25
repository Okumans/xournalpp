/*
 * Xournal++
 *
 * Every output of the document gets the selected elements and the text being typed
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../TextEditorTestPeer.h"
#include "../control/ToolFixture.h"
#include "../plugin/LuaApiFixture.h"
#include "control/jobs/PdfExportJob.h"
#include "control/tools/EditSelection.h"
#include "control/tools/TextEditor.h"
#include "model/Text.h"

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

    /// Selects a new stroke, which takes it off its layer
    void selectAStroke() {
        Stroke* stroke = addStroke(100);
        onLayer = elementCount();
        auto selection = SelectionFactory::createFromElementOnActiveLayer(control.get(), page, view, stroke);
        xournal->setSelection(selection.release());
        ASSERT_EQ(elementCount(), onLayer - 1);
    }

    void expectReleased() {
        EXPECT_EQ(xournal->getSelection(), nullptr);
        EXPECT_EQ(elementCount(), onLayer);
    }

    size_t onLayer = 0;
};

TEST_F(OutputReleaseTest, PrintPutsTheSelectionBack) {
    selectAStroke();
    control->print();
    expectReleased();
}

TEST_F(OutputReleaseTest, PrintSelectedPagesPutsTheSelectionBack) {
    selectAStroke();
    control->printSelectedPages();
    expectReleased();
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

// The user can select between the dialog and the job
TEST_F(OutputReleaseTest, AnExportJobPutsTheSelectionBack) {
    selectAStroke();
    auto* job = new PdfExportJob(control.get(), fs::path(g_get_tmp_dir()) / "xoj-output-release.pdf");
    expectReleased();
    job->unref();
}

#ifdef ENABLE_PLUGINS
TEST_F(OutputReleaseTest, LuaExportPutsTheSelectionBack) {
    selectAStroke();
    const fs::path out = fs::path(g_get_tmp_dir()) / "xoj-output-release-lua.pdf";
    TestPlugin plugin(control.get(), "function run() app.export{ outputFile = [==[" + out.string() + "]==] } end");
    ASSERT_TRUE(plugin.call("run"));
    pump();
    expectReleased();
    fs::remove(out);
}
#endif

}  // namespace
