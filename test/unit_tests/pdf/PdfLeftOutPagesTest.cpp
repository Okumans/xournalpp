/*
 * Xournal++
 *
 * A PDF which is written without a page of another one holds nothing of that page. Looked for in all objects of the
 * written file with QPDF, not with a viewer.
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <set>
#include <string>
#include <vector>

#include <config-features.h>
#include <glib.h>
#include <gtest/gtest.h>

#ifdef ENABLE_QPDF

#include <qpdf/DLL.h>
#if QPDF_MAJOR_VERSION == 11
#define POINTERHOLDER_TRANSITION 4
#endif
#include <qpdf/Buffer.hh>
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFObjectHandle.hh>
#include <qpdf/QPDFWriter.hh>

#include "control/ExportHelper.h"
#include "control/OutputSource.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/XojPage.h"
#include "pdf/base/PdfDocumentEditor.h"
#include "pdf/base/QPdfNamedTargets.h"

#include "DocumentEdit.h"
#include "PdfFromObjects.h"
#include "filesystem.h"

namespace {

/// A way by which the third page (object 5), or something of it, stays reachable
struct Route {
    std::string name;
    std::string catalog{};                  ///< more entries of the catalog
    std::string pages{};                    ///< more entries of the root of the page tree
    std::string first{};                    ///< more entries of page 1
    std::string third{};                    ///< more entries of page 3
    std::vector<std::string> objects{};     ///< from object 10 on
    std::vector<std::string> gone{};        ///< markers, beside "SECRET-CONTENT", which must not be written
    std::vector<std::string> stays{};       ///< markers which belong to the document or to a kept page
    std::string thirdResources = "<< >>";   ///< of page 3; empty if inherited
};

std::string stream(const std::string& dictionary, const std::string& data) {
    return "<< " + dictionary + " /Length " + std::to_string(data.size()) + " >>\nstream\n" + data + "\nendstream";
}

/// A form XObject which shows this text
std::string form(const std::string& text) {
    return stream("/Type /XObject /Subtype /Form /BBox [0 0 100 20]", "BT (" + text + ") Tj ET");
}

/// Objects 1: catalog, 2: page tree, 3 to 5: the pages, 6 to 8: their content, 9: outline root
xoj::pdf::PdfBytes make(const Route& r) {
    const auto page = [](const std::string& content, const std::string& more) {
        return "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 260] /Contents " + content + " " + more + " >>";
    };
    const std::string none = "/Resources << >> ";
    std::vector<std::string> objects = {
            "<< /Type /Catalog /Pages 2 0 R " + r.catalog + " >>",
            "<< /Type /Pages /Kids [3 0 R 4 0 R 5 0 R] /Count 3 " + r.pages + " >>",
            page("6 0 R", (r.pages.empty() ? none : "") + r.first),
            page("7 0 R", r.pages.empty() ? none : ""),
            page("8 0 R", (r.thirdResources.empty() ? "" : "/Resources " + r.thirdResources + " ") + r.third),
            stream("", "BT (KEPT-ONE) Tj ET"),
            stream("", "BT (KEPT-TWO) Tj ET"),
            stream("", "BT (SECRET-CONTENT) Tj ET"),
            "<< /Type /Outlines >>",
    };
    objects.insert(objects.end(), r.objects.begin(), r.objects.end());
    return xoj::test::pdfFromObjects(objects);
}

std::vector<Route> routes() {
    const std::string link = "<< /Type /Annot /Subtype /Link /Rect [0 0 10 10] /Border [0 0 0] ";
    return {
            {.name = "nothing"},
            {.name = "destsDictionary", .catalog = "/Dests << /three [5 0 R /Fit] >>"},
            {.name = "nameTree", .catalog = "/Names << /Dests << /Names [(three) [5 0 R /Fit]] >> >>"},
            {.name = "linkOfPageOne", .first = "/Annots [10 0 R]", .objects = {link + "/Dest [5 0 R /Fit] >>"}},
            {.name = "actionOfPageOne",
             .first = "/Annots [10 0 R]",
             .objects = {link + "/A << /S /GoTo /D [5 0 R /Fit] >> >>"}},
            {.name = "bookmark",
             .catalog = "/Outlines 10 0 R",
             .objects = {"<< /Type /Outlines /First 11 0 R /Last 11 0 R /Count 1 >>",
                         "<< /Title (Three) /Parent 10 0 R /Dest [5 0 R /Fit] >>"}},
            {.name = "openAction", .catalog = "/OpenAction [5 0 R /Fit]"},
            {.name = "additionalActions",
             .catalog = "/AA << /WC << /S /GoTo /D [5 0 R /Fit] >> >>",
             .first = "/AA << /O << /S /GoTo /D [5 0 R /Fit] >> >>"},
            {.name = "pageLabels", .catalog = "/PageLabels << /Nums [0 << /S /D >> 2 << /S /r >>] >>"},
            {.name = "structureTree",
             .catalog = "/StructTreeRoot 10 0 R /MarkInfo << /Marked true >>",
             .first = "/StructParents 0",
             .third = "/StructParents 1",
             .objects =
                     {"<< /Type /StructTreeRoot /K 11 0 R /ParentTree 14 0 R /IDTree << /Names [(a) 13 0 R] >> >>",
                      "<< /Type /StructElem /S /Document /P 10 0 R /K [12 0 R 13 0 R] >>",
                      "<< /Type /StructElem /S /P /P 11 0 R /Pg 3 0 R /K 0 /ActualText (KEPT-SPOKEN) >>",
                      "<< /Type /StructElem /S /P /P 11 0 R /Pg 5 0 R /K 0 /ID (a) /ActualText (SECRET-SPOKEN) "
                      "/Alt (SECRET-ALT) /T (SECRET-TITLE) >>",
                      "<< /Nums [0 [12 0 R] 1 [13 0 R]] >>"},
             .gone = {"SECRET-SPOKEN", "SECRET-ALT", "SECRET-TITLE"},
             .stays = {"KEPT-SPOKEN"}},
            {.name = "markedContentInAForm",
             .catalog = "/StructTreeRoot 10 0 R",
             .objects = {"<< /Type /StructTreeRoot /K 11 0 R >>",
                         "<< /Type /StructElem /S /Figure /P 10 0 R /K << /Type /MCR /Pg 5 0 R /Stm 12 0 R /MCID 0 "
                         ">> >>",
                         form("SECRET-FORM")},
             .gone = {"SECRET-FORM"}},
            {.name = "objectReference",
             .catalog = "/StructTreeRoot 10 0 R",
             .third = "/Annots [12 0 R]",
             .objects = {"<< /Type /StructTreeRoot /K 11 0 R >>",
                         "<< /Type /StructElem /S /Annot /P 10 0 R /K << /Type /OBJR /Pg 5 0 R /Obj 12 0 R >> >>",
                         "<< /Type /Annot /Subtype /Text /Rect [0 0 10 10] /Contents (SECRET-NOTE) >>"},
             .gone = {"SECRET-NOTE"}},
            {.name = "threads",
             .catalog = "/Threads [10 0 R]",
             .first = "/B [11 0 R]",
             .third = "/B [12 0 R]",
             .objects = {"<< /Type /Thread /F 11 0 R /I << /Title (KEPT-ARTICLE) >> >>",
                         "<< /Type /Bead /T 10 0 R /N 12 0 R /V 12 0 R /P 3 0 R /R [0 0 10 10] >>",
                         "<< /Type /Bead /N 11 0 R /V 11 0 R /P 5 0 R /R [0 0 10 10] >>"},
             .stays = {"KEPT-ARTICLE"}},
            {.name = "formField",
             .catalog = "/AcroForm << /Fields [10 0 R] >>",
             .third = "/Annots [10 0 R]",
             .objects = {"<< /Type /Annot /Subtype /Widget /FT /Tx /T (name) /V (SECRET-VALUE) /Rect [0 0 100 20] "
                         "/P 5 0 R /AP << /N 11 0 R >> >>",
                         form("SECRET-APPEARANCE")},
             .gone = {"SECRET-VALUE", "SECRET-APPEARANCE"}},
            {.name = "formFieldWithWidgets",
             .catalog = "/AcroForm << /Fields [10 0 R] /CO [10 0 R] >>",
             .third = "/Annots [11 0 R]",
             .objects = {"<< /FT /Tx /T (name) /V (SECRET-VALUE) /Kids [11 0 R] >>",
                         "<< /Type /Annot /Subtype /Widget /Parent 10 0 R /Rect [0 0 100 20] /P 5 0 R "
                         "/AP << /N 12 0 R >> >>",
                         form("SECRET-APPEARANCE")},
             .gone = {"SECRET-VALUE", "SECRET-APPEARANCE"}},
            {.name = "formFieldOnTwoPages",
             .catalog = "/AcroForm << /Fields [10 0 R] >>",
             .first = "/Annots [11 0 R]",
             .third = "/Annots [12 0 R]",
             .objects = {"<< /FT /Tx /T (name) /V (KEPT-VALUE) /Kids [11 0 R 12 0 R] >>",
                         "<< /Type /Annot /Subtype /Widget /Parent 10 0 R /Rect [0 0 100 20] /P 3 0 R >>",
                         "<< /Type /Annot /Subtype /Widget /Parent 10 0 R /Rect [0 0 100 20] /P 5 0 R "
                         "/AP << /N 13 0 R >> >>",
                         form("SECRET-APPEARANCE")},
             .gone = {"SECRET-APPEARANCE"},
             .stays = {"KEPT-VALUE"}},
            {.name = "fileOfAnAnnotation",
             .third = "/Annots [10 0 R]",
             .objects = {"<< /Type /Annot /Subtype /FileAttachment /Rect [0 0 10 10] /FS 11 0 R >>",
                         "<< /Type /Filespec /F (a.txt) /EF << /F 12 0 R >> >>", stream("", "SECRET-FILE")},
             .gone = {"SECRET-FILE"}},
            {.name = "fileOfTheDocument",
             .catalog = "/Names << /EmbeddedFiles << /Names [(a.txt) 10 0 R] >> >>",
             .objects = {"<< /Type /Filespec /F (a.txt) /EF << /F 11 0 R >> >>", stream("", "KEPT-FILE")},
             .stays = {"KEPT-FILE"}},
            {.name = "layers",
             .catalog = "/OCProperties << /OCGs [10 0 R] /D << /Order [10 0 R] >> >>",
             .third = "",
             .objects = {"<< /Type /OCG /Name (KEPT-LAYER) >>"},
             .stays = {"KEPT-LAYER"},
             .thirdResources = "<< /Properties << /oc 10 0 R >> >>"},
            {.name = "resourcesOfThePageTree",
             .pages = "/Resources << /XObject << /Three 10 0 R >> >>",
             .objects = {form("SECRET-SHARED")},
             .gone = {"SECRET-SHARED"},
             .thirdResources = ""},
    };
}


/// Everything written in the file: every object, the streams uncompressed
std::string contentOf(const std::string& bytes) {
    QPDF pdf;
    pdf.processMemoryFile("written", bytes.data(), bytes.size());
    std::string all;
    for (auto& object: pdf.getAllObjects()) {
        if (object.isStream()) {
            all += object.getDict().unparse();
            const auto data = object.getStreamData(qpdf_dl_all);
            all.append(reinterpret_cast<const char*>(data->getBuffer()), data->getSize());
        } else {
            all += object.unparseResolved();
        }
        all += '\n';
    }
    for (const auto& warning: pdf.getWarnings()) {
        ADD_FAILURE() << "the written file is damaged: " << warning.what();
    }
    return all;
}

void expectNothingOfPageThree(const Route& r, const std::string& written) {
    const std::string content = contentOf(written);
    EXPECT_EQ(content.find("SECRET-CONTENT"), std::string::npos) << "the content of page 3 is written";
    for (const auto& marker: r.gone) {
        EXPECT_EQ(content.find(marker), std::string::npos) << marker << " of page 3 is written";
    }
    for (const auto& marker: r.stays) {
        EXPECT_NE(content.find(marker), std::string::npos) << marker << " is lost";
    }
    EXPECT_NE(content.find("KEPT-ONE"), std::string::npos);
}

struct TempDir {
    fs::path dir;
    TempDir() {
        gchar* raw = g_dir_make_tmp("xpp-leftout-XXXXXX", nullptr);
        dir = fs::path(raw);
        g_free(raw);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};

std::string read(const fs::path& path) {
    gchar* data = nullptr;
    gsize size = 0;
    EXPECT_TRUE(g_file_get_contents(path.string().c_str(), &data, &size, nullptr)) << path;
    std::string res(data ? data : "", size);
    g_free(data);
    return res;
}

enum class Left { OUT_OF_THE_EXPORT, DELETED, HIDDEN };

std::string exportWithout(const Route& r, Left how) {
    TempDir tmp;
    DocumentHandler handler;
    Document doc(&handler);
    EXPECT_TRUE(doc.readPdf({}, true, true, std::make_unique<std::string>(*make(r))));
    EXPECT_EQ(doc.getPageCount(), 3U);
    if (how == Left::DELETED) {
        doc.deletePage(xoj::test::writeTo(doc), 2);
    } else if (how == Left::HIDDEN) {
        const PageRef page = doc.getPage(2);
        page->setLayerVisible(xoj::test::writeTo(*page), 0, false);
    }
    const auto out = tmp.dir / "out.pdf";
    ExportHelper::exportPdf(OutputSource::headless(doc), out, how == Left::OUT_OF_THE_EXPORT ? "1-2" : nullptr,
                            nullptr, EXPORT_BACKGROUND_ALL, false, PdfExportBackend::QPDF);
    return read(out);
}

class LeftOutPages: public testing::TestWithParam<Route> {};

TEST_P(LeftOutPages, ofAnExportOfSomePages) {
    expectNothingOfPageThree(GetParam(), exportWithout(GetParam(), Left::OUT_OF_THE_EXPORT));
}

TEST_P(LeftOutPages, deletedFromTheNotebook) {
    expectNothingOfPageThree(GetParam(), exportWithout(GetParam(), Left::DELETED));
}

TEST_P(LeftOutPages, withAHiddenBackground) {
    expectNothingOfPageThree(GetParam(), exportWithout(GetParam(), Left::HIDDEN));
}

TEST_P(LeftOutPages, prunedFromThePdfOfTheNotebook) {
    const auto pruned = xoj::pdf::PdfDocumentEditor::pruneToPages(make(GetParam()), {0, 1});
    ASSERT_NE(pruned, nullptr);
    expectNothingOfPageThree(GetParam(), *pruned);
}

TEST_P(LeftOutPages, notTakenIntoAnotherPdf) {
    TempDir tmp;
    const auto source = tmp.dir / "source.pdf";
    const auto bytes = make(GetParam());
    ASSERT_TRUE(g_file_set_contents(source.string().c_str(), bytes->data(), static_cast<gssize>(bytes->size()),
                                    nullptr));
    const auto result = xoj::pdf::PdfDocumentEditor::appendPagesFromFile(nullptr, source, {0, 1});
    ASSERT_TRUE(result) << result.errorMessage;
    Route r = GetParam();
    r.stays.clear();  // The document itself stays behind
    expectNothingOfPageThree(r, *result.bytes);
}

/// Page 1 draws one of the images which all pages list, and leads to page 2 by a link, a named target and a form field
Route sharedWithKeptPages() {
    return {.name = "kept",
            .catalog = "/Names << /Dests << /Names [(two) [4 0 R /Fit]] >> >> /AcroForm << /Fields [13 0 R] >>",
            .pages = "/Resources << /XObject << /One 10 0 R /Three 11 0 R >> >>",
            .first = "/Annots [12 0 R 13 0 R]",
            .third = "/Annots [14 0 R]",
            .objects = {form("KEPT-IMAGE"), form("SECRET-SHARED"),
                        "<< /Type /Annot /Subtype /Link /Rect [0 0 10 10] /Dest (two) >>",
                        "<< /Type /Annot /Subtype /Widget /FT /Tx /T (kept) /V (KEPT-VALUE) /Rect [0 0 100 20] "
                        "/P 3 0 R >>",
                        "<< /Type /Annot /Subtype /Popup /Rect [0 0 10 10] /Parent 12 0 R >>"},
            .gone = {"SECRET-SHARED"},
            .stays = {"KEPT-IMAGE", "KEPT-VALUE"},
            .thirdResources = ""};
}

TEST(LeftOutPagesKeep, whatTheOtherPagesUse) {
    Route r = sharedWithKeptPages();
    // Page 1 draws the first image
    const auto bytes = make(r);
    QPDF source;
    source.processMemoryFile("source", bytes->data(), bytes->size());
    source.getObjectByID(6, 0).replaceStreamData("BT (KEPT-ONE) Tj ET /One Do", QPDFObjectHandle::newNull(),
                                                 QPDFObjectHandle::newNull());
    QPDFWriter writer(source);
    writer.setOutputMemory();
    writer.write();
    const auto buffer = writer.getBufferSharedPointer();
    const auto withDrawing = std::make_shared<const std::string>(
            reinterpret_cast<const char*>(buffer->getBuffer()), buffer->getSize());

    const auto pruned = xoj::pdf::PdfDocumentEditor::pruneToPages(withDrawing, {0, 1});
    ASSERT_NE(pruned, nullptr);
    expectNothingOfPageThree(r, *pruned);

    QPDF out;
    out.processMemoryFile("pruned", pruned->data(), pruned->size());
    const auto pages = out.getAllPages();
    ASSERT_EQ(pages.size(), 2U);
    auto annotations = pages[0].getKey("/Annots");
    xoj::pdf::NamedTargets names(out);
    const auto target = names.resolve(annotations.getArrayItem(0).getKey("/Dest"));
    ASSERT_TRUE(target.isArray());
    EXPECT_EQ(target.getArrayItem(0).getObjGen(), pages[1].getObjGen()) << "the link to page 2";
    EXPECT_EQ(out.getRoot().getKey("/AcroForm").getKey("/Fields").getArrayNItems(), 1);
}

TEST(LeftOutPagesKeep, theAnnotationsOfAPageShownTwiceWhereItIsHiddenOnce) {
    const Route r{.name = "twice",
                  .third = "/Annots [10 0 R]",
                  .objects = {"<< /Type /Annot /Subtype /Text /Rect [0 0 10 10] /Contents (KEPT-NOTE) >>"}};
    for (size_t hidden: {0U, 1U}) {
        TempDir tmp;
        DocumentHandler handler;
        Document doc(&handler);
        ASSERT_TRUE(doc.readPdf({}, true, true, std::make_unique<std::string>(*make(r))));
        doc.insertPage(xoj::test::writeTo(doc), std::make_shared<XojPage>(*doc.getPage(2)), 3);
        const PageRef page = doc.getPage(2 + hidden);
        page->setLayerVisible(xoj::test::writeTo(*page), 0, false);
        const auto out = tmp.dir / "out.pdf";
        ExportHelper::exportPdf(OutputSource::headless(doc), out, nullptr, nullptr, EXPORT_BACKGROUND_ALL, false,
                                PdfExportBackend::QPDF);
        const std::string content = contentOf(read(out));
        EXPECT_NE(content.find("SECRET-CONTENT"), std::string::npos) << "shown once: " << hidden;
        EXPECT_NE(content.find("KEPT-NOTE"), std::string::npos) << hidden;
    }
}

INSTANTIATE_TEST_SUITE_P(Routes, LeftOutPages, testing::ValuesIn(routes()),
                         [](const auto& info) { return info.param.name; });

}  // namespace

#endif
