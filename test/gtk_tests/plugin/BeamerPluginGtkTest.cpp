/*
 * Xournal++
 *
 * GTK integration tests: the BeamerPresentation plugin which comes with the application, and app.getPageLabel(),
 * which it is built on.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

#include <config-features.h>
#include <config-test.h>
#include <glib/gstdio.h>
#include <gtest/gtest.h>

#include "../gui/SidebarGtkFixture.h"

#ifdef ENABLE_PLUGINS

#include "control/files/DocumentOpener.h"
#include "control/pages/PageController.h"
#include "plugin/Plugin.h"
#include "undo/UndoRedoHandler.h"

using namespace xoj::sidebar_test;

namespace {

/// A PDF with one empty page per label. Written by hand: what cairo does with page labels depends on its version.
void writePdf(const fs::path& file, const std::vector<std::string>& labels) {
    std::string kids;
    std::string nums;
    std::vector<std::string> objects(2);
    for (size_t i = 0; i < labels.size(); ++i) {
        objects.emplace_back("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] >>");
        kids += std::to_string(objects.size()) + " 0 R ";
        nums += std::to_string(i) + " << /P (" + labels[i] + ") >> ";
    }
    objects[0] = "<< /Type /Catalog /Pages 2 0 R /PageLabels << /Nums [" + nums + "] >> >>";
    objects[1] = "<< /Type /Pages /Count " + std::to_string(labels.size()) + " /Kids [" + kids + "] >>";

    std::string pdf = "%PDF-1.7\n";
    std::string offsets;
    for (size_t i = 0; i < objects.size(); ++i) {
        char entry[32];
        g_snprintf(entry, sizeof(entry), "%010zu 00000 n \n", pdf.size());
        offsets += entry;
        pdf += std::to_string(i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n";
    }
    const std::string count = std::to_string(objects.size() + 1);
    const size_t xref = pdf.size();
    pdf += "xref\n0 " + count + "\n0000000000 65535 f \n" + offsets + "trailer\n<< /Size " + count +
           " /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    std::ofstream(file, std::ios::binary) << pdf;
}

class BeamerPluginGtkTest: public SidebarGtkFixture {
protected:
    void SetUp() override {
        SidebarGtkFixture::SetUp();
        char* made = g_dir_make_tmp("xoj-beamer-XXXXXX", nullptr);
        ASSERT_TRUE(made);
        dir = fs::path(made);
        g_free(made);
    }

    void TearDown() override {
        SidebarGtkFixture::TearDown();
        fs::remove_all(dir);
    }

    /// A document with the pages of a PDF with these page labels
    void openPdfWithLabels(std::initializer_list<const char*> labels) {
        const fs::path file = dir / "slides.pdf";
        writePdf(file, {labels.begin(), labels.end()});
        const auto loaded = std::make_shared<bool>(false);  // for a late callback
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(file, false, -1,
                                                                             [loaded](bool ok) { *loaded = ok; });
        ASSERT_TRUE(*loaded);
        runMainLoop();
    }

    void insertPlainPage(size_t position) {
        control->getPageController().insertPage(std::make_shared<XojPage>(595, 842), position, false);
        runMainLoop(30);
    }

    /// For every page the number of the PDF page behind it, counted from 1, or 0
    std::vector<size_t> pdfPages() {
        std::vector<size_t> result;
        Document* doc = control->getDocument();
        doc->lock_shared();
        for (size_t i = 0; i < doc->getPageCount(); ++i) {
            const auto page = doc->getPage(i);
            result.push_back(page->getBackgroundType().isPdfPage() ? page->getPdfPageNr() + 1 : 0);
        }
        doc->unlock_shared();
        return result;
    }

    bool clean() {
        Plugin plugin(control.get(), "BeamerPresentation",
                      fs::path(PROJECT_SOURCE_DIR) / "plugins" / "BeamerPresentation");
        plugin.setEnabled(true);
        plugin.loadScript();
        const bool ok = plugin.call("BeamerClean");
        runMainLoop();
        return ok;
    }

    fs::path dir;
};

using Pages = std::vector<size_t>;

TEST_F(BeamerPluginGtkTest, cleanLeavesOnePagePerSlide) {
    openPdfWithLabels({"1", "1", "1", "2", "3", "3"});
    EXPECT_TRUE(clean());
    EXPECT_EQ(pdfPages(), (Pages{1, 4, 5}));
}

TEST_F(BeamerPluginGtkTest, cleanDeletesNoPageWhichIsNotFromThePdf) {
    openPdfWithLabels({"1"});
    insertPlainPage(1);
    insertPlainPage(2);
    insertPlainPage(3);
    EXPECT_TRUE(clean());
    EXPECT_EQ(pdfPages(), (Pages{1, 0, 0, 0}));
}

TEST_F(BeamerPluginGtkTest, cleanWorksOnAMixOfPdfAndPlainPages) {
    openPdfWithLabels({"1", "1", "2", "2"});
    insertPlainPage(0);
    insertPlainPage(1);
    insertPlainPage(4);
    insertPlainPage(5);
    ASSERT_EQ(pdfPages(), (Pages{0, 0, 1, 2, 0, 0, 3, 4}));
    EXPECT_TRUE(clean());
    EXPECT_EQ(pdfPages(), (Pages{0, 0, 1, 0, 0, 3}));
}

// The second "2" is deleted first: it is in the selection, which the action "delete-page" would delete as a whole
TEST_F(BeamerPluginGtkTest, cleanIgnoresThePagesSelectedInTheSidebar) {
    openPdfWithLabels({"1", "1", "2", "2"});
    showTab(PAGES_TAB);
    control->getScrollHandler()->jumpToPage(2);
    control->firePageSelected(size_t{2});
    runMainLoop();
    pressKey(card(3), GDK_KEY_space, GDK_CONTROL_MASK);
    ASSERT_EQ(sidebar()->getSelectedPages(), (std::vector<size_t>{2, 3}));

    EXPECT_TRUE(clean());
    EXPECT_EQ(pdfPages(), (Pages{1, 3}));

    control->getUndoRedoHandler()->undo();  // one step for all of them
    runMainLoop();
    EXPECT_EQ(pdfPages(), (Pages{1, 2, 3, 4}));
}

TEST_F(BeamerPluginGtkTest, aPageLabelWhichDoesNotExistIsNilAndAMessage) {
    openPdfWithLabels({"i", "ii"});
    {
        std::ofstream(dir / "plugin.ini") << "[about]\nauthor=test\nversion=1\ndescription=test\n"
                                             "[default]\nenabled=true\n[plugin]\nmainfile=main.lua\n";
        std::ofstream(dir / "main.lua") << "function labels()\n"
                                           "  assert(app.getPageLabel(2) == 'ii')\n"
                                           "  for _, nr in ipairs({0, 3, -1}) do\n"
                                           "    local label, message = app.getPageLabel(nr)\n"
                                           "    assert(label == nil)\n"
                                           "    assert(message == 'page nr ' .. nr .. ' is out of range', message)\n"
                                           "  end\n"
                                           "end\n";
    }
    Plugin plugin(control.get(), "labels", dir);
    plugin.loadScript();
    EXPECT_TRUE(plugin.call("labels"));
}

}  // namespace

#endif
