/*
 * Xournal++
 *
 * Exporting several images writes files the file chooser never showed: they are not replaced without a question
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <functional>
#include <memory>
#include <string>

#include <glib.h>

#include "control/exportformat/PngExportFormat.h"
#include "control/jobs/ExportParameters.h"
#include "model/DocumentWrite.h"

#include "ToolFixture.h"
#include "WaitFor.h"

namespace {
/// As xoj::test::waitFor, with the time which running LaTeX or an export may take on a busy machine
bool waitFor(const std::function<bool()>& condition) { return xoj::test::waitFor(condition, 20); }

/// The open question, if any
AdwMessageDialog* question() {
    GListModel* windows = gtk_window_get_toplevels();
    for (guint i = 0; i < g_list_model_get_n_items(windows); i++) {
        auto* w = static_cast<GtkWidget*>(g_list_model_get_item(windows, i));
        g_object_unref(w);
        if (ADW_IS_MESSAGE_DIALOG(w) && gtk_widget_get_visible(w)) {
            return ADW_MESSAGE_DIALOG(w);
        }
    }
    return nullptr;
}

std::string content(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

class ExportOverwrite: public ToolFixture, public ::testing::Test {
protected:
    void SetUp() override {
        ToolFixture::setUp();
        // The warnings of a start without configuration files are not the question this test is about
        while (auto* warning = question()) {
            gtk_window_destroy(GTK_WINDOW(warning));
        }
        control->getDocument()->addPage(DocumentWrite(*control->getDocument()),
                                        std::make_shared<XojPage>(100.0, 100.0));

        gchar* tmp = g_dir_make_tmp("xoj-export-XXXXXX", nullptr);
        ASSERT_NE(tmp, nullptr);
        dir = tmp;
        g_free(tmp);
    }

    void TearDown() override {
        ToolFixture::tearDown();
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    void exportImages() {
        auto params =
                std::make_unique<ExportParameters>(ExportParameters{false,
                                                                    EXPORT_BACKGROUND_ALL,
                                                                    PdfExportBackend::DEFAULT,
                                                                    {EXPORT_QUALITY_DPI, 20},
                                                                    {{0, 1}},
                                                                    control->getExports().getFormats().find("png")});
        control->getExports().askAndStart(dir / "holiday.png", std::move(params));
    }

    void answer(GtkResponseType response) {
        AdwMessageDialog* dialog = question();
        ASSERT_NE(dialog, nullptr);
        adw_message_dialog_response(dialog, std::to_string(response).c_str());
    }

    xoj::exporting::PngExportFormat png;
    fs::path dir;
};
}  // namespace

TEST_F(ExportOverwrite, asksBeforeReplacingNumberedImages) {
    std::ofstream(dir / "holiday-2.png") << "precious";

    exportImages();
    ASSERT_TRUE(waitFor([] { return question() != nullptr; }));
    EXPECT_NE(std::string(adw_message_dialog_get_body(question())).find('1'), std::string::npos)
            << adw_message_dialog_get_body(question());
    answer(GTK_RESPONSE_CANCEL);
    pump();
    EXPECT_EQ(content(dir / "holiday-2.png"), "precious");
    EXPECT_FALSE(fs::exists(dir / "holiday-1.png"));

    exportImages();
    ASSERT_TRUE(waitFor([] { return question() != nullptr; }));
    answer(GTK_RESPONSE_OK);
    ASSERT_TRUE(waitFor(
            [this] { return fs::exists(dir / "holiday-1.png") && content(dir / "holiday-2.png") != "precious"; }));
}

TEST_F(ExportOverwrite, doesNotAskWhenNothingIsInTheWay) {
    exportImages();
    ASSERT_TRUE(waitFor([this] { return fs::exists(dir / "holiday-2.png"); }));
    EXPECT_EQ(question(), nullptr);
}
