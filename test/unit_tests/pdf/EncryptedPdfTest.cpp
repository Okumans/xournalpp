/*
 * Xournal++
 *
 * Tests for loading a PDF which needs a password
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_QPDF

#ifdef ENABLE_QPDF

#include <memory>
#include <string>

#include <gtest/gtest.h>
#include <qpdf/DLL.h>
#if QPDF_MAJOR_VERSION == 11
#define POINTERHOLDER_TRANSITION 4
#endif
#include <poppler.h>
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFWriter.hh>

#include "pdf/base/XojPdfDocument.h"
#include "pdf/base/XojPdfPage.h"

#include "PdfFromObjects.h"

namespace {

xoj::pdf::PdfBytes encrypted(const char* password) {
    const auto plain = xoj::test::pdfFromObjects({
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 /MediaBox [0 0 100 100] >>",
            "<< /Type /Page /Parent 2 0 R >>",
    });
    QPDF pdf;
    pdf.processMemoryFile("plain", plain->data(), plain->size());
    QPDFWriter writer(pdf);
    writer.setOutputMemory();
    writer.setR6EncryptionParameters(password, "owner", true, true, true, true, true, true, qpdf_r3p_full, true);
    writer.write();
    const auto buffer = writer.getBufferSharedPointer();
    return std::make_shared<const std::string>(reinterpret_cast<const char*>(buffer->getBuffer()), buffer->getSize());
}

/// @return the error code, or -1 if the document was loaded
int loadError(const xoj::pdf::PdfBytes& bytes, const std::string& password) {
    XojPdfDocument doc;
    GError* error = nullptr;
    if (doc.load(bytes, password, &error)) {
        EXPECT_EQ(doc.getPageCount(), 1U);
        EXPECT_DOUBLE_EQ(doc.getPage(0)->getWidth(), 100);
        return -1;
    }
    const int code = error && error->domain == POPPLER_ERROR ? error->code : -2;
    g_clear_error(&error);
    return code;
}

TEST(EncryptedPdfTest, anEmptyOrWrongPasswordFailsWithAnError) {
    const auto bytes = encrypted("secret");
    EXPECT_EQ(loadError(bytes, ""), POPPLER_ERROR_ENCRYPTED);
    EXPECT_EQ(loadError(bytes, "wrong"), POPPLER_ERROR_ENCRYPTED);
}

TEST(EncryptedPdfTest, theRightPasswordOpensTheDocument) {
    EXPECT_EQ(loadError(encrypted("secret"), "secret"), -1);
    // Not the same bytes in Latin-1 as in UTF-8
    EXPECT_EQ(loadError(encrypted("p\xc3\xa4ssword"), "p\xc3\xa4ssword"), -1);
}

}  // namespace

#endif  // ENABLE_QPDF
