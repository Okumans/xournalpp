#include "PdfDocumentEditor.h"

#include <algorithm>  // for binary_search
#include <exception>  // for exception
#include <set>        // for set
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
#include <qpdf/QPDFNameTreeObjectHelper.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>
#include <qpdf/QPDFWriter.hh>

#include "util/StringUtils.h"  // for char_cast

#include "PdfPageTransformer.h"  // for PdfPageTransformer
#endif

namespace xoj::pdf {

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

/**
 * The targets which a file names (in the catalog's /Dests, or in its name tree) are lost with its catalog when its
 * pages are copied into another PDF, where the same names may stand for other places.
 */
class NamedTargets {
public:
    explicit NamedTargets(QPDF& pdf):
            dictionary(pdf.getRoot().getKey("/Dests")),
            tree(pdf.getRoot().getKey("/Names").isDictionary() ? pdf.getRoot().getKey("/Names").getKey("/Dests") :
                                                                 QPDFObjectHandle::newNull()),
            pdf(pdf) {}

    /// The explicit destination (an array) which `target` stands for. Anything else if there is none.
    QPDFObjectHandle resolve(QPDFObjectHandle target) {
        if (target.isName()) {
            target = lookUp(target.getName());
        } else if (target.isString()) {
            const std::string name = target.getUTF8Value();
            QPDFObjectHandle found;
            if (tree.isDictionary() && QPDFNameTreeObjectHelper(tree, pdf).findObject(name, found)) {
                target = found;
            } else {
                target = lookUp("/" + name);
            }
        }
        return target.isDictionary() ? target.getKey("/D") : target;
    }

private:
    QPDFObjectHandle lookUp(const std::string& name) {
        return dictionary.isDictionary() ? dictionary.getKey(name) : QPDFObjectHandle::newNull();
    }

    QPDFObjectHandle dictionary;
    QPDFObjectHandle tree;
    QPDF& pdf;
};

/// Gives the links of the page explicit targets. Those which lead to a page not in `taken` lose theirs.
void resolveLinks(QPDFPageObjectHelper page, NamedTargets& names, const std::set<QPDFObjGen>& taken) {
    auto annotations = page.getObjectHandle().getKey("/Annots");
    if (!annotations.isArray()) {
        return;
    }
    auto resolveKey = [&](QPDFObjectHandle holder, const std::string& key, QPDFObjectHandle owner,
                          const std::string& ownerKey) {
        const auto target = names.resolve(holder.getKey(key));
        if (target.isArray() && target.getArrayNItems() > 0 && taken.count(target.getArrayItem(0).getObjGen())) {
            holder.replaceKey(key, target);
        } else {
            owner.removeKey(ownerKey);
        }
    };
    for (auto& annotation: annotations.aitems()) {
        if (!annotation.isDictionary() || !annotation.getKey("/Subtype").isNameAndEquals("/Link")) {
            continue;
        }
        if (annotation.hasKey("/Dest")) {
            resolveKey(annotation, "/Dest", annotation, "/Dest");
        }
        if (auto action = annotation.getKey("/A");
            action.isDictionary() && action.getKey("/S").isNameAndEquals("/GoTo")) {
            resolveKey(action, "/D", annotation, "/A");
        }
    }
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

        std::set<QPDFObjGen> taken;
        for (size_t n: pages) {
            taken.insert(pageAt(sourcePages, n).getObjectHandle().getObjGen());
        }
        NamedTargets names(from);
        for (size_t n: pages) {
            resolveLinks(sourcePages[n], names, taken);
        }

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

auto PdfDocumentEditor::transformPages(const PdfBytes& base, const std::vector<PdfPageTransform>& transforms,
                                       const std::string& password) -> PdfEditResult {
    try {
        if (!base) {
            throw std::runtime_error(_("The PDF is missing."));
        }
        QPDF pdf;
        open(pdf, base, password);
        PdfPageTransformer transformer(pdf);

        PdfEditResult res;
        for (const auto& t: transforms) {
            res.pages.push_back(transformer.transform(t));
        }
        transformer.finish();
        res.bytes = write(pdf);
        return res;
    } catch (const std::exception& e) {
        return failure(e);
    }
}

bool PdfDocumentEditor::isSupported() { return true; }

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

auto PdfDocumentEditor::transformPages(const PdfBytes&, const std::vector<PdfPageTransform>&, const std::string&)
        -> PdfEditResult {
    return notSupported();
}

bool PdfDocumentEditor::isSupported() { return false; }

bool PdfDocumentEditor::canPrune() { return false; }

auto PdfDocumentEditor::pruneToPages(const PdfBytes& base, const std::vector<size_t>&, const std::string&, std::string*)
        -> PdfBytes {
    return base;
}

#endif

}  // namespace xoj::pdf
