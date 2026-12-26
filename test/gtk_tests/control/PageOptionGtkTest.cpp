/*
 * Xournal++
 *
 * GTK integration tests: the page asked for (--page, app.openFile()) is shown also for a file which was never open,
 * so that nothing is remembered about it.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include <cairo-pdf.h>
#include <config-test.h>
#include <glib/gstdio.h>
#include <gtest/gtest.h>

#include "../gui/SidebarGtkFixture.h"
#include "control/files/DocumentOpener.h"
#include "control/settings/MetadataManager.h"

using namespace xoj::sidebar_test;

namespace {

class PageOptionGtkTest: public SidebarGtkFixture {
protected:
    void SetUp() override {
        SidebarGtkFixture::SetUp();
        char* made = g_dir_make_tmp("xoj-page-option-XXXXXX", nullptr);
        ASSERT_TRUE(made);
        dir = fs::path(made);
        g_free(made);
        file = dir / "three.pdf";
        cairo_surface_t* pdf = cairo_pdf_surface_create(file.string().c_str(), 595, 842);
        cairo_t* cr = cairo_create(pdf);
        for (int i = 0; i < 3; ++i) {
            cairo_show_page(cr);
        }
        cairo_destroy(cr);
        cairo_surface_destroy(pdf);
        ASSERT_FALSE(MetadataManager::getForFile(file));
    }

    void TearDown() override {
        SidebarGtkFixture::TearDown();
        fs::remove_all(dir);
    }

    bool shows(size_t page) {
        const bool result = waitFor([&]() { return control->getCurrentPageNo() == page; });
        // Nothing still on its way changes it again
        runMainLoop();
        return result && control->getCurrentPageNo() == page;
    }

    fs::path dir;
    fs::path file;
};

TEST_F(PageOptionGtkTest, theCommandLinePageIsShown) {
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(file, false, 2,
                                                                         [](bool ok) { ASSERT_TRUE(ok); });
    EXPECT_TRUE(shows(2)) << control->getCurrentPageNo();
}

TEST_F(PageOptionGtkTest, thePageOfOpenFileIsShown) {
    // As app.openFile(path, 2, true)
    control->getDocumentOpener().openFile(file, [](bool ok) { ASSERT_TRUE(ok); }, 1, true);
    EXPECT_TRUE(shows(1)) << control->getCurrentPageNo();
}

TEST_F(PageOptionGtkTest, noPageAskedForAndAPageWhichDoesNotExistStayOnTheFirst) {
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(file, false, -1,
                                                                         [](bool ok) { ASSERT_TRUE(ok); });
    EXPECT_TRUE(shows(0)) << control->getCurrentPageNo();
    bool opened = false;
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(file, false, 98, [&opened](bool ok) {
        ASSERT_TRUE(ok);
        opened = true;
    });
    ASSERT_TRUE(waitFor([&opened] { return opened; }));
    runMainLoop();  // A scroll to another page would still be on its way
    EXPECT_LT(control->getCurrentPageNo(), 3u);
}

}  // namespace
