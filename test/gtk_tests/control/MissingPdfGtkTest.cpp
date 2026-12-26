/*
 * Xournal++
 *
 * A notebook whose PDF is gone: what the answers to that question do to its pages
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <adwaita.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/files/DocumentOpener.h"
#include "undo/UndoRedoHandler.h"

#include "ToolFixture.h"

namespace {

class MissingPdf: public ::testing::Test, protected ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
        gchar* tmp = g_dir_make_tmp("xoj-missing-pdf-XXXXXX", nullptr);
        ASSERT_NE(tmp, nullptr);
        dir = tmp;
        g_free(tmp);
    }
    void TearDown() override {
        if (control) {
            tearDown();
        }
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    static AdwMessageDialog* question(const std::string& heading) {
        GListModel* windows = gtk_window_get_toplevels();
        for (guint i = 0; i < g_list_model_get_n_items(windows); i++) {
            auto* w = static_cast<GtkWidget*>(g_list_model_get_item(windows, i));
            g_object_unref(w);
            if (ADW_IS_MESSAGE_DIALOG(w) && gtk_widget_get_visible(w) &&
                adw_message_dialog_get_heading(ADW_MESSAGE_DIALOG(w)) == heading) {
                return ADW_MESSAGE_DIALOG(w);
            }
        }
        return nullptr;
    }

    std::vector<PageTypeFormat> backgrounds() const {
        std::vector<PageTypeFormat> out;
        Document* doc = control->getDocument();
        for (size_t i = 0; i < doc->getPageCount(); ++i) {
            out.push_back(doc->getPage(i)->getBackgroundType().format);
        }
        return out;
    }

    fs::path dir;
};

// R9-1
TEST_F(MissingPdf, removingThePdfBackgroundLeavesTheOtherPagesAlone) {
    // A notebook as upstream writes it: it names a PDF elsewhere, which has been moved since
    auto page = [](const std::string& background) {
        return "<page width=\"595\" height=\"842\">\n<background " + background + "/>\n<layer/>\n</page>\n";
    };
    const fs::path file = dir / "notes.xoj";
    std::ofstream(file) << "<?xml version=\"1.0\" standalone=\"no\"?>\n<xournal creator=\"test\" fileversion=\"4\">\n" +
                                   page("type=\"pdf\" domain=\"absolute\" filename=\"" + (dir / "gone.pdf").string() +
                                        "\" pageno=\"1\"") +
                                   page("type=\"solid\" color=\"#ffffffff\" style=\"lined\"") +
                                   page("type=\"solid\" color=\"#ffffffff\" style=\"graph\"") + "</xournal>\n";
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(file, false, -1, [](bool) {});
    pump();
    const std::vector<PageTypeFormat> before{PageTypeFormat::Pdf, PageTypeFormat::Lined, PageTypeFormat::Graph};
    ASSERT_EQ(backgrounds(), before);
    control->getUndoRedoHandler()->clearContents();
    AdwMessageDialog* dialog = nullptr;
    for (int i = 0; i < 200 && !(dialog = question("Missing PDF background file")); ++i) {
        g_usleep(10000);
        pump();
    }
    ASSERT_NE(dialog, nullptr);

    adw_message_dialog_response(dialog, "2");  // Remove PDF Background
    pump();
    auto expected = before;
    expected.front() = PageTypeFormat::Plain;
    EXPECT_EQ(backgrounds(), expected);

    control->getUndoRedoHandler()->undo();
    EXPECT_EQ(backgrounds(), before);
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo()) << "one step";
}

}  // namespace
