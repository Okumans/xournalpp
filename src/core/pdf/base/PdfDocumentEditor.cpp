#include "PdfDocumentEditor.h"

#include <algorithm>  // for binary_search
#include <exception>  // for exception
#include <stdexcept>  // for runtime_error
#include <utility>    // for move

#include "util/PlaceholderString.h"  // for PlaceholderString
#include "util/i18n.h"               // for _, _F, FS

#include "config-features.h"  // for ENABLE_QPDF

#ifdef ENABLE_QPDF
#include <qpdf/DLL.h>
#if QPDF_MAJOR_VERSION == 11
#define POINTERHOLDER_TRANSITION 4  // Only used for QPDF 11
#endif
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>
#include <qpdf/QPDFWriter.hh>

#include "util/StringUtils.h"  // for char_cast
#endif

namespace xoj::pdf {

int PdfDocumentEditor::normalizeDegrees(int degreesCW) { return ((degreesCW % 360) + 360) % 360; }

#ifdef ENABLE_QPDF

namespace {
/// The QPDF refers to the bytes: they must outlive it
void open(QPDF& pdf, const PdfBytes& bytes, const std::string& password) {
    pdf.processMemoryFile("background", bytes->data(), bytes->size(), password.empty() ? nullptr : password.c_str());
}

PdfBytes write(QPDF& pdf) {
    QPDFWriter writer(pdf);
    writer.setOutputMemory();
    writer.write();
    const auto buffer = writer.getBufferSharedPointer();
    return std::make_shared<const std::string>(reinterpret_cast<const char*>(buffer->getBuffer()), buffer->getSize());
}

QPDFPageObjectHelper pageAt(const std::vector<QPDFPageObjectHelper>& pages, size_t n) {
    if (n >= pages.size()) {
        throw std::runtime_error(FS(_F("There is no page {1} in a PDF of {2} pages.") % (n + 1) % pages.size()));
    }
    return pages[n];
}

QPDFPageObjectHelper copyOf(QPDFPageObjectHelper page, QPDF& owner) {
    page.getObjectHandle().makeResourcesIndirect(owner);
    return page.shallowCopyPage();
}

PdfEditResult failure(const std::exception& e) {
    PdfEditResult res;
    res.errorMessage = FS(_F("Could not edit the PDF: {1}") % e.what());
    return res;
}
}  // namespace

auto PdfDocumentEditor::appendPagesFromFile(const PdfBytes& base, const fs::path& source,
                                            const std::vector<size_t>& pages, const std::string& password)
        -> PdfEditResult {
    try {
        QPDF from;  // The pages are copied in write(): must outlive the result
        from.processFile(char_cast(source.u8string().c_str()));
        const auto sourcePages = QPDFPageDocumentHelper(from).getAllPages();

        QPDF pdf;
        if (base && !base->empty()) {
            open(pdf, base, password);
        } else {
            pdf.emptyPDF();
        }
        QPDFPageDocumentHelper helper(pdf);
        const size_t firstNew = helper.getAllPages().size();

        PdfEditResult res;
        for (size_t n: pages) {
            helper.addPage(pageAt(sourcePages, n), false);
            res.pages.push_back(firstNew + res.pages.size());
        }
        res.bytes = write(pdf);
        return res;
    } catch (const std::exception& e) {
        return failure(e);
    }
}

auto PdfDocumentEditor::rotatePages(const PdfBytes& base, const std::vector<PdfPageRotation>& rotations,
                                    const std::string& password) -> PdfEditResult {
    try {
        if (!base) {
            throw std::runtime_error(_("The PDF is missing."));
        }
        QPDF pdf;
        open(pdf, base, password);
        QPDFPageDocumentHelper helper(pdf);
        auto pages = helper.getAllPages();

        PdfEditResult res;
        for (const auto& rotation: rotations) {
            auto page = pageAt(pages, rotation.page);
            size_t index = rotation.page;
            if (rotation.copy) {
                page = copyOf(page, pdf);
                helper.addPage(page, false);
                index = pages.size();
                pages.push_back(page);
            }
            page.rotatePage(normalizeDegrees(rotation.degreesCW), true);
            res.pages.push_back(index);
        }
        res.bytes = write(pdf);
        return res;
    } catch (const std::exception& e) {
        return failure(e);
    }
}

bool PdfDocumentEditor::canPrune() { return true; }

auto PdfDocumentEditor::pruneToPages(const PdfBytes& base, const std::vector<size_t>& pages,
                                     const std::string& password, std::string* errorMessage) -> PdfBytes {
    try {
        if (!base) {
            throw std::runtime_error(_("The PDF is missing."));
        }
        QPDF pdf;
        open(pdf, base, password);
        QPDFPageDocumentHelper helper(pdf);
        const auto allPages = helper.getAllPages();
        if (!pages.empty()) {
            pageAt(allPages, pages.back());  // throws if out of range
        }
        if (pages.size() == allPages.size()) {
            return base;
        }
        for (size_t n = 0; n < allPages.size(); ++n) {
            if (!std::binary_search(pages.begin(), pages.end(), n)) {
                helper.removePage(allPages[n]);
                // Bookmarks and links still refer to the page: without this, its content would stay in the file
                pdf.replaceObject(allPages[n].getObjectHandle().getObjGen(), QPDFObjectHandle::newNull());
            }
        }
        return write(pdf);
    } catch (const std::exception& e) {
        if (errorMessage) {
            *errorMessage = failure(e).errorMessage;
        }
        return nullptr;
    }
}

#else

static PdfEditResult notSupported() {
    PdfEditResult res;
    res.errorMessage = _("This version of Xournal++ was built without QPDF, which is needed to edit PDF pages.");
    return res;
}

auto PdfDocumentEditor::appendPagesFromFile(const PdfBytes&, const fs::path&, const std::vector<size_t>&,
                                            const std::string&) -> PdfEditResult {
    return notSupported();
}

auto PdfDocumentEditor::rotatePages(const PdfBytes&, const std::vector<PdfPageRotation>&, const std::string&)
        -> PdfEditResult {
    return notSupported();
}

bool PdfDocumentEditor::canPrune() { return false; }

auto PdfDocumentEditor::pruneToPages(const PdfBytes& base, const std::vector<size_t>&, const std::string&, std::string*)
        -> PdfBytes {
    return base;
}

#endif

}  // namespace xoj::pdf
