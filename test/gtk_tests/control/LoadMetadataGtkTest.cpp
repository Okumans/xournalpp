/*
 * Xournal++
 *
 * GTK integration tests: which page and zoom are seen after a file was opened, for the first time or again.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include <cmath>
#include <fstream>
#include <memory>

#include <config-test.h>
#include <gtest/gtest.h>

#include "../gui/SidebarGtkFixture.h"
#include "control/files/DocumentOpener.h"
#include "control/settings/MetadataManager.h"
#include "control/zoom/ZoomControl.h"
#include "gui/Layout.h"
#include "gui/XournalView.h"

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

/// Files which were never opened before: nothing is remembered about them
class FirstOpeningGtkTest: public SidebarGtkFixture {
protected:
    void SetUp() override {
        gchar* made = g_dir_make_tmp("xopp-first-opening-XXXXXX", nullptr);  // a name no other run had
        ASSERT_NE(made, nullptr);
        dir = made;
        g_free(made);
        SidebarGtkFixture::SetUp();
    }
    void TearDown() override {
        SidebarGtkFixture::TearDown();
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    /// Pages which are much smaller than the one of the document before, so that fitting the width enlarges them a lot
    fs::path smallPages(const char* name) const {
        std::ofstream out(dir / name);
        out << "<?xml version=\"1.0\" standalone=\"no\"?>\n<xournal creator=\"test\" fileversion=\"4\">\n";
        for (int i = 0; i < 6; ++i) {
            out << "<page width=\"200\" height=\"260\"><background type=\"solid\" color=\"#ffffffff\" "
                   "style=\"plain\"/><layer/></page>\n";
        }
        out << "</xournal>\n";
        return dir / name;
    }

    void open(const fs::path& file, int page = -1) {
        const auto loaded = std::make_shared<bool>(false);  // for a late callback
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(file, false, page,
                                                                             [loaded](bool ok) { *loaded = ok; });
        ASSERT_TRUE(waitFor([loaded] { return *loaded; }));
        runMainLoop();
    }
    /// Scrolled up as far as going to the first page does it, which leaves a few pixels of the space above it out. A
    /// page which fits into the view is centered, so its place on the screen says nothing
    void expectTheBeginning() const {
        Layout* layout = window->getXournal()->getLayout();
        const double top = layout->getVisibleRect().y;
        EXPECT_LE(top, 10);
        EXPECT_GE(layout->getPixelCoordinatesOfEntry(0).y, top);
        EXPECT_EQ(control->getCurrentPageNo(), 0U);
    }

    fs::path dir;
};

TEST_F(FirstOpeningGtkTest, aDocumentIsSeenFromItsBeginning) {
    ZoomControl* zoom = control->getZoomControl();
    zoom->setZoomFitMode(true);
    runMainLoop();
    const double before = zoom->getZoom();
    open(smallPages("first.xopp"));
    ASSERT_EQ(control->getDocument()->getPageCount(), 6U);
    EXPECT_GT(zoom->getZoom(), 1.5 * before) << "the width is fitted";
    expectTheBeginning();
}

TEST_F(FirstOpeningGtkTest, thePageWhichWasAskedForIsSeen) {
    control->getZoomControl()->setZoomFitMode(true);
    runMainLoop();
    open(smallPages("asked.xopp"), 3);
    EXPECT_EQ(control->getCurrentPageNo(), 3U);
}

TEST_F(FirstOpeningGtkTest, aNewDocumentIsSeenFromItsBeginning) {
    open(smallPages("other.xopp"), 4);
    ASSERT_EQ(control->getCurrentPageNo(), 4U);
    control->getZoomControl()->setZoomFitMode(false);
    control->getZoomControl()->setZoom(control->getZoomControl()->getZoom() / 2);
    open({});
    ASSERT_EQ(control->getDocument()->getPageCount(), 1U);
    expectTheBeginning();
}

}  // namespace
