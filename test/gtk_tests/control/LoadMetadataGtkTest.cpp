/*
 * Xournal++
 *
 * GTK integration tests: going back to the page and zoom of the last time, a moment after a file was opened.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include <cmath>
#include <memory>

#include <config-test.h>
#include <gtest/gtest.h>

#include "../gui/SidebarGtkFixture.h"
#include "control/files/DocumentOpener.h"
#include "control/settings/MetadataManager.h"
#include "control/zoom/ZoomControl.h"

using namespace xoj::sidebar_test;

namespace {

class LoadMetadataGtkTest: public SidebarGtkFixture {
protected:
    void SetUp() override {
        SidebarGtkFixture::SetUp();
        if (!window) {
            return;
        }
        const fs::path file = GET_TESTFILE(u8"packaged_xopp/pdfBackground/old.xopp.bg.pdf");
        {
            MetadataManager lastTime;
            lastTime.storeMetadata(file, 0, 1.7);
        }
        ASSERT_TRUE(MetadataManager::getForFile(file));
        control->getZoomControl()->setZoomFitMode(false);
        const auto loaded = std::make_shared<bool>(false);  // for a late callback
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(file, false, 0,
                                                                             [loaded](bool ok) { *loaded = ok; });
        ASSERT_TRUE(*loaded);
    }
};

TEST_F(LoadMetadataGtkTest, theZoomIsBack) {
    auto* zoom = control->getZoomControl();
    auto isBack = [zoom]() { return std::abs(zoom->getZoom() - 1.7 * zoom->getZoom100Value()) < 1e-6; };
    ASSERT_FALSE(isBack());
    EXPECT_TRUE(waitFor(isBack)) << zoom->getZoom();
    // Nothing that is still on its way after opening the file changes it again
    runMainLoop();
    EXPECT_TRUE(isBack()) << zoom->getZoom();
}

TEST_F(LoadMetadataGtkTest, closingTheWindowRightAfterOpeningAFileIsSafe) {
    control->getScheduler()->stop();
    window.reset();
    runMainLoop();
}

TEST_F(LoadMetadataGtkTest, closingEverythingRightAfterOpeningAFileIsSafe) {
    control->getScheduler()->stop();
    const PoisonFreedMemory poison;
    window.reset();
    control.reset();
    runMainLoop();
}

}  // namespace
