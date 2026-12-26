/*
 * Xournal++
 *
 * What an autosave, and the emergency save after a crash, write while a selection or a running gesture holds elements
 * which are then not on their layer
 *
 * @license GNU GPLv2 or later
 */

#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/CrashHandler.h"
#include "control/RecentManager.h"
#include "control/ToolHandler.h"
#include "control/WorkRecovery.h"
#include "control/files/Autosave.h"
#include "control/files/DocumentOpener.h"
#include "control/jobs/AutosaveJob.h"
#include "control/xojfile/LoadHandler.h"
#include "model/Element.h"

#include "ToolFixture.h"

namespace {

class HeldElementsSaveGtk: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
        dir = fs::path(g_get_tmp_dir()) / ("xoj-held-" + std::to_string(getpid()));
        fs::create_directories(dir);
        control->getDocument()->setFilepath(dir / "doc.xopp");
        choose(TOOL_PEN);
        drag(100, 200, 500, 200);
        drag(100, 400, 500, 400);
    }
    void TearDown() override {
        if (control) {
            tearDown();
            fs::remove_all(dir);
        }
    }

    void press(double x, double y) { view->onButtonPressEvent(pos(x, y)); }
    void move(double x, double y) { view->onMotionNotifyEvent(pos(x, y)); }
    void release(double x, double y) { view->onButtonReleaseEvent(pos(x, y)); }
    void drag(double x1, double y1, double x2, double y2) {
        press(x1, y1);
        move((x1 + x2) / 2, (y1 + y2) / 2);
        move(x2, y2);
        release(x2, y2);
        pump();
    }

    /// The tops of the elements of the file, in the order of the layer
    static std::vector<long> topsIn(const fs::path& file) {
        std::vector<std::string> errors;
        LoadHandler loader(&errors);
        auto doc = loader.loadDocument(file);
        std::vector<long> tops;
        for (const Element* e: doc->getPage(0)->getSelectedLayer()->getElementsView()) {
            tops.push_back(std::lround(e->getBoundingBox().y / 10) * 10);
        }
        return tops;
    }

    std::vector<long> autosaved() {
        auto* job = new AutosaveJob(control->getAutosave());
        job->run();
        job->unref();
        pump();
        return topsIn(dir / ".doc.autosave.xopp");
    }

    std::vector<long> emergencySaved() {
        const fs::path file = Util::getConfigFile("emergencysave.xopp");
        fs::remove(file);
        setEmergencyDocument(control->getDocument());
        emergencySave();
        setEmergencyDocument(nullptr);
        auto tops = topsIn(file);
        fs::remove(file);
        return tops;
    }

    void selectUpperStroke() {
        choose(TOOL_SELECT_RECT);
        drag(50, 150, 550, 250);
        ASSERT_NE(xournal->getSelection(), nullptr);
        ASSERT_EQ(page->getSelectedLayer()->getElementsView().size(), 2U) << "it stays on the layer";
    }

    fs::path dir;
};

const std::vector<long> BOTH = {200, 400};

TEST_F(HeldElementsSaveGtk, anAutosaveDuringAVerticalSpaceDragKeepsTheElements) {
    choose(TOOL_VERTICAL_SPACE);
    press(300, 300);
    move(300, 350);
    ASSERT_EQ(page->getSelectedLayer()->getElementsView().size(), 1U);

    EXPECT_EQ(autosaved(), BOTH);

    // The drag goes on
    move(300, 400);
    release(300, 400);
    EXPECT_EQ(autosaved(), (std::vector<long>{200, 500}));
}

TEST_F(HeldElementsSaveGtk, anEmergencySaveDuringAVerticalSpaceDragKeepsTheElements) {
    choose(TOOL_VERTICAL_SPACE);
    press(300, 300);
    move(300, 350);

    EXPECT_EQ(emergencySaved(), BOTH);
    release(300, 350);
}

TEST_F(HeldElementsSaveGtk, anAutosaveKeepsTheSelectedElementsAtTheirDepth) {
    selectUpperStroke();

    EXPECT_EQ(autosaved(), BOTH);
    EXPECT_NE(xournal->getSelection(), nullptr);
}

TEST_F(HeldElementsSaveGtk, anAutosaveWritesAMovedSelectionWhereItWasReleased) {
    selectUpperStroke();
    // As the input handler drags a selection (zoom 1: its pixels are page units)
    auto* selection = xournal->getSelection();
    selection->mouseDown(CURSOR_SELECTION_MOVE, 300, 200);
    selection->mouseMove(300, 250, false, false);
    selection->mouseMove(300, 300, false, false);
    EXPECT_EQ(autosaved(), BOTH) << "while dragging: the release changes the document";
    selection->mouseUp();
    pump();
    ASSERT_NE(xournal->getSelection(), nullptr);
    EXPECT_EQ(autosaved(), (std::vector<long>{300, 400})) << "dropped, still selected";
    EXPECT_EQ(emergencySaved(), (std::vector<long>{300, 400}));

    // Saving did not move anything: the element arrives where it was dropped
    control->clearSelection();
    EXPECT_EQ(autosaved(), (std::vector<long>{300, 400}));
}

TEST_F(HeldElementsSaveGtk, anEmergencySaveWhichIsRestoredIsNotARecentDocument) {
    const fs::path file = Util::getConfigFile("emergencysave.xopp");
    setEmergencyDocument(control->getDocument());
    emergencySave();
    setEmergencyDocument(nullptr);

    // The next program starts with an empty document
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
    const auto loaded = std::make_shared<bool>(false);  // for a late callback
    control->getWorkRecovery().restoreWork({{file}, {}, std::nullopt},
                                           [loaded](RestoredWork* failed) { *loaded = !failed; });
    pump();
    ASSERT_TRUE(*loaded);

    for (const auto& info: RecentManager::getRecentFiles().recentXoppFiles) {
        auto uri = xoj::util::OwnedCString::assumeOwnership(
                g_filename_from_uri(gtk_recent_info_get_uri(info.get()), nullptr, nullptr));
        EXPECT_STRNE(uri.get(), file.string().c_str());
    }
    fs::remove(file);
}

}  // namespace
