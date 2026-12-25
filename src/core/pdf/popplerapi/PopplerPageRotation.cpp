#include "PopplerPageRotation.h"

#include <optional>  // for optional
#include <utility>   // for move
#include <vector>    // for vector

#include "config-features.h"  // for ENABLE_QPDF

#ifdef ENABLE_QPDF
#include <exception>  // for exception

#include <glib.h>  // for g_warning
#include <qpdf/DLL.h>
#if QPDF_MAJOR_VERSION == 11
#define POINTERHOLDER_TRANSITION 4  // Only used for QPDF 11
#endif
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>

#include "util/StringUtils.h"  // for char_cast
#endif

namespace xoj::popplerapi {

namespace {

struct PdfSource {
    std::shared_ptr<const std::string> bytes;
    fs::path file;
    std::string password;
    std::optional<std::vector<int>> rotations;  ///< Read on the first question
};

constexpr auto KEY = "xoj-pdf-source";

std::vector<int> readRotations(const PdfSource& source) {
    std::vector<int> res;
#ifdef ENABLE_QPDF
    try {
        QPDF pdf;
        const char* password = source.password.empty() ? nullptr : source.password.c_str();
        if (source.bytes) {
            pdf.processMemoryFile("background", source.bytes->data(), source.bytes->size(), password);
        } else {
            pdf.processFile(char_cast(source.file.u8string().c_str()), password);
        }
        QPDFPageDocumentHelper helper(pdf);
        helper.pushInheritedAttributesToPage();
        for (auto& page: helper.getAllPages()) {
            auto rotate = page.getObjectHandle().getKey("/Rotate");
            const int degrees = rotate.isInteger() ? static_cast<int>((rotate.getIntValue() % 360 + 360) % 360) : 0;
            res.push_back(degrees % 90 == 0 ? degrees : 0);
        }
    } catch (const std::exception& e) {
        g_warning("Could not read the rotation of the PDF pages: %s", e.what());
    }
#endif
    return res;
}

}  // namespace

void rememberPdfSource(PopplerDocument* document, std::shared_ptr<const std::string> bytes, fs::path file,
                       std::string password) {
    auto* source = new PdfSource{std::move(bytes), std::move(file), std::move(password), std::nullopt};
    g_object_set_data_full(G_OBJECT(document), KEY, source,
                           [](gpointer data) { delete static_cast<PdfSource*>(data); });
}

int pageRotation(PopplerDocument* document, size_t page) {
    auto* source = static_cast<PdfSource*>(g_object_get_data(G_OBJECT(document), KEY));
    if (!source) {
        return 0;
    }
    if (!source->rotations) {
        source->rotations = readRotations(*source);
    }
    return page < source->rotations->size() ? (*source->rotations)[page] : 0;
}

}  // namespace xoj::popplerapi
