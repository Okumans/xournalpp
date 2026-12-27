/*
 * Xournal++
 *
 * Progressive PDF export of a layer range builds the pages up within the range
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <poppler.h>

#include "control/ExportHelper.h"
#include "control/OutputSource.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/Text.h"
#include "model/XojPage.h"

#include "DocumentEdit.h"
#include "filesystem.h"

namespace {
/// What can be read on each page of the progressive export of one page with the layers "one", "two" and "three"
std::vector<std::string> exportedPages(const char* layerRange) {
    Document doc(nullptr);
    auto page = std::make_shared<XojPage>(200.0, 200.0, true);
    double y = 20;
    for (const char* word: {"one", "two", "three"}) {
        auto* layer = new Layer();
        auto text = std::make_unique<Text>();
        text->setText(word);
        text->move(20, y += 30);
        layer->addElement(xoj::test::writeTo(*layer), std::move(text));
        page->addLayer(xoj::test::writeTo(*page), layer);
    }
    doc.addPage(xoj::test::writeTo(doc), page);

    const auto out = fs::temp_directory_path() / "xoj-progressive-range.pdf";
    ExportHelper::exportPdf(OutputSource::headless(doc), out, nullptr, layerRange, EXPORT_BACKGROUND_ALL, true,
                            PdfExportBackend::CAIRO);

    gchar* uri = g_filename_to_uri(out.string().c_str(), nullptr, nullptr);
    PopplerDocument* pdf = poppler_document_new_from_file(uri, nullptr, nullptr);
    g_free(uri);
    std::vector<std::string> res;
    for (int i = 0; pdf && i < poppler_document_get_n_pages(pdf); i++) {
        PopplerPage* p = poppler_document_get_page(pdf, i);
        gchar* text = poppler_page_get_text(p);
        std::string words;
        for (const char* word: {"one", "two", "three"}) {
            if (std::string(text).find(word) != std::string::npos) {
                words += words.empty() ? word : std::string(" ") + word;
            }
        }
        res.push_back(words);
        g_free(text);
        g_object_unref(p);
    }
    if (pdf) {
        g_object_unref(pdf);
    }
    std::error_code ec;
    fs::remove(out, ec);
    return res;
}
using Pages = std::vector<std::string>;
}  // namespace

TEST(ProgressiveLayerRange, buildsUpWithinTheRange) {
    EXPECT_EQ(exportedPages(nullptr), (Pages{"one", "one two", "one two three"}));
    EXPECT_EQ(exportedPages("2-3"), (Pages{"two", "two three"}));
    EXPECT_EQ(exportedPages("1,3"), (Pages{"one", "one three"}));
    EXPECT_EQ(exportedPages("2"), (Pages{"two"}));
    // A page without any of the layers is still exported once
    EXPECT_EQ(exportedPages("7"), (Pages{""}));
}
