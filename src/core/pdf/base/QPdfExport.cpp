#include "QPdfExport.h"

#ifdef ENABLE_QPDF

#include <algorithm>
#include <cerrno>   // for errno
#include <cstdio>   // for FILE, fclose, ferror
#include <cstring>  // for strerror
#include <memory>   // for unique_ptr
#include <optional>
#include <set>
#include <shared_mutex>
#include <sstream>    // for ostringstream
#include <stdexcept>  // for runtime_error
#include <vector>     // for vector

#include <glib/gstdio.h>  // for g_fopen
#include <qpdf/DLL.h>
#if QPDF_MAJOR_VERSION == 11
#define POINTERHOLDER_TRANSITION 4  // Only used for QPDF 11
#endif
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFMatrix.hh>
#include <qpdf/QPDFObjectHandle.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>
#include <qpdf/QPDFWriter.hh>

#include "model/Document.h"   // for Document
#include "util/Assert.h"      // for xoj_assert
#include "util/Util.h"        // for npos
#include "util/i18n.h"        // for _
#include "util/safe_casts.h"  // for strict_cast

#include "QPdfLeftOutPages.h"  // for leaveOutPages
#include "QPdfNamedTargets.h"  // for NamedTargets
#include "config.h"            // for PROJECT_STRING
#include "filesystem.h"        // for path

QPdfExport::QPdfExport(const Document* doc, ProgressListener* progressListener):
        HybridPdfExport(doc, progressListener) {}

QPdfExport::~QPdfExport() = default;

static void reorderBackgrounds(QPDF& background, const std::vector<HybridPdfExport::OutputPageInfo>& outputPageInfos) {
    auto pageHelper = QPDFPageDocumentHelper(background);
    // We may need to shuffle the pages around: Remember the original pages addresses.
    auto backgroundPages = pageHelper.getAllPages();
    auto count = backgroundPages.size();
    // Count occurrences of background pages: the user might have duplicated or removed pages
    auto occurrences = HybridPdfExport::countOccurrences(count, outputPageInfos);

    size_t nbValidPages = 0;
    std::optional<QPDFPageObjectHelper> lastPageSet;
    for (size_t i = 0; i < outputPageInfos.size(); i++) {
        auto n = outputPageInfos[i].pdfBackgroundPageNumber;
        if (n != npos) {
#if QPDF_MAJOR_VERSION >= 11
            if (const auto& ps = background.getAllPages();
                !ps[nbValidPages].isSameObjectAs(backgroundPages[n].getObjectHandle())) {
#else
            {
                const auto& ps = background.getAllPages();
#endif
                if (nbValidPages > 0) {
                    auto prevPage = ps[nbValidPages - 1];
                    pageHelper.removePage(backgroundPages[n]);
                    pageHelper.addPageAt(backgroundPages[n], false, prevPage);
                } else {
                    pageHelper.removePage(backgroundPages[n]);
                    pageHelper.addPage(backgroundPages[n], true);
                }
            }
            if (occurrences[n].number >= 2) {
                // Keep a copy for next time
                backgroundPages[n].getObjectHandle().makeResourcesIndirect(background);
                backgroundPages[n] = backgroundPages[n].shallowCopyPage();
                pageHelper.addPage(backgroundPages[n], false);  // Append the copy
#if QPDF_MAJOR_VERSION >= 11
                xoj_assert(background.getAllPages().back().isSameObjectAs(backgroundPages[n].getObjectHandle()));
#endif
            }
            nbValidPages++;
            occurrences[n].number--;
        }
    }

    // The backgrounds are in place. Remove the unused backgrounds.
    auto pages = pageHelper.getAllPages();  // Makes a copy of the vector, so the iterators don't get invalidated
    for (auto it = std::next(pages.begin(), as_signed(nbValidPages)); it != pages.end(); it++) {
        pageHelper.removePage(*it);
    }
    xoj_assert(as_signed(background.getAllPages().size()) ==
               std::count_if(outputPageInfos.begin(), outputPageInfos.end(),
                             [](auto&& a) { return a.pdfBackgroundPageNumber != npos; }));
}

/// Whether the bookmark leads to one of these pages
static bool leadsTo(QPDFObjectHandle item, xoj::pdf::NamedTargets& names, const std::set<QPDFObjGen>& pages) {
    auto target = item.getKey("/Dest");
    if (auto action = item.getKey("/A"); action.isDictionary() && action.getKey("/S").isNameAndEquals("/GoTo")) {
        target = action.getKey("/D");
    }
    target = names.resolve(target);
    return target.isArray() && target.getArrayNItems() > 0 && pages.count(target.getArrayItem(0).getObjGen());
}

/// Makes these the bookmarks below `parent`
static void setBookmarks(QPDFObjectHandle parent, std::vector<QPDFObjectHandle>& items) {
    const bool closed = parent.getKey("/Count").isInteger() && parent.getKey("/Count").getIntValue() < 0;
    for (const char* key: {"/First", "/Last", "/Count"}) {
        parent.removeKey(key);
    }
    if (items.empty()) {
        return;
    }
    long long shown = 0;  // When `parent` is open
    for (size_t i = 0; i < items.size(); i++) {
        items[i].replaceKey("/Parent", parent);
        items[i].removeKey("/Prev");
        items[i].removeKey("/Next");
        if (i > 0) {
            items[i].replaceKey("/Prev", items[i - 1]);
            items[i - 1].replaceKey("/Next", items[i]);
        }
        auto below = items[i].getKey("/Count");
        shown += 1 + (below.isInteger() ? std::max(below.getIntValue(), 0LL) : 0LL);
    }
    parent.replaceKey("/First", items.front());
    parent.replaceKey("/Last", items.back());
    parent.replaceKey("/Count", QPDFObjectHandle::newInteger(closed ? -shown : shown));
}

/// The bookmarks below `parent` without those of the removed pages: the children of such a one take its place
static std::vector<QPDFObjectHandle> keptBookmarks(QPDFObjectHandle parent, xoj::pdf::NamedTargets& names,
                                                   const std::set<QPDFObjGen>& removed, std::set<QPDFObjGen>& seen) {
    std::vector<QPDFObjectHandle> kept;
    for (auto item = parent.getKey("/First"); item.isDictionary() && seen.insert(item.getObjGen()).second;
         item = item.getKey("/Next")) {
        auto below = keptBookmarks(item, names, removed, seen);
        if (leadsTo(item, names, removed)) {
            kept.insert(kept.end(), below.begin(), below.end());
        } else {
            setBookmarks(item, below);
            kept.push_back(item);
        }
    }
    return kept;
}

/// The outline of the background stays as it is, but for the bookmarks of the pages which are not exported: the same
/// as XojCairoPdfExport::populatePdfOutline makes
static void removeBookmarks(QPDF& pdf, const std::set<QPDFObjGen>& removed) {
    auto outlines = pdf.getRoot().getKey("/Outlines");
    if (removed.empty() || !outlines.isDictionary()) {
        return;
    }
    xoj::pdf::NamedTargets names(pdf);
    std::set<QPDFObjGen> seen;
    auto kept = keptBookmarks(outlines, names, removed, seen);
    setBookmarks(outlines, kept);
}

/**
 * Adds the links to a page of the output.
 * @param toPage from the coordinates of a PDF page as high as the page of the notebook to those of the page
 */
static void addLinks(QPDF& pdf, QPDFObjectHandle page, const std::vector<QPDFObjectHandle>& pages,
                     const HybridPdfExport::OutputPageInfo& info, const QPDFMatrix& toPage) {
    if (info.links.empty()) {
        return;
    }
    // A new array: copies of a page share theirs
    auto annotations = QPDFObjectHandle::newArray();
    if (auto old = page.getKey("/Annots"); old.isArray()) {
        for (int i = 0; i < old.getArrayNItems(); i++) {
            annotations.appendItem(old.getArrayItem(i));
        }
    }
    for (const auto& link: info.links) {
        const auto& a = link.area;
        const auto rect = toPage.transformRectangle(
                QPDFObjectHandle::Rectangle(a.x, info.height - a.y - a.height, a.x + a.width, info.height - a.y));
        auto annotation = "<< /Type /Annot /Subtype /Link /Border [0 0 0] /F 4 >>"_qpdf;
        annotation.replaceKey("/Rect", QPDFObjectHandle::newArray(rect));
        if (link.page) {
            auto destination = QPDFObjectHandle::newArray();
            destination.appendItem(pages.at(*link.page));
            for (const char* entry: {"/XYZ", "", "", ""}) {
                destination.appendItem(*entry ? QPDFObjectHandle::newName(entry) : QPDFObjectHandle::newNull());
            }
            annotation.replaceKey("/Dest", destination);
        } else {
            auto action = "<< /Type /Action /S /URI >>"_qpdf;
            action.replaceKey("/URI", QPDFObjectHandle::newString(link.uri));
            annotation.replaceKey("/A", action);
        }
        annotations.appendItem(pdf.makeIndirectObject(annotation));
    }
    page.replaceKey("/Annots", annotations);
}

bool QPdfExport::overlayAndSave(const fs::path& saveDestination, std::stringstream& overlaystream,
                                const std::vector<OutputPageInfo>& outputPageInfos) {
    try {
        auto overlaydata = overlaystream.str();  // Should probably be kept alive until we are done (not sure)
        QPDF overlay;
        overlay.processMemoryFile("overlay", overlaydata.data(), overlaydata.length());

        QPDF background;
        std::shared_lock lock(*doc);
        const auto pdfBytes = doc->getPdfBytes();  // shared: stays alive without the lock
        const std::string password = doc->getPassword();
        const fs::path pdfFile = doc->getPdfFilepath();
        lock.unlock();
        const char* pw = password.empty() ? nullptr : password.c_str();
        if (pdfBytes && !pdfBytes->empty()) {
            background.processMemoryFile("background", pdfBytes->data(), pdfBytes->size(), pw);
        } else {
            background.processFile(char_cast(pdfFile.u8string().c_str()), pw);  // TODO: UTF8 is ok?
        }

        std::vector<QPDFObjectHandle> originalPages = background.getAllPages();

        reorderBackgrounds(background, outputPageInfos);

        // What of the background is left out: before anything is put over its pages
        std::vector<QPDFObjectHandle> shownPages;
        std::vector<QPDFObjectHandle> hiddenPages;
        std::set<QPDFObjGen> removedPages;
        std::vector<QPDFObjectHandle> removed;
        for (const auto& info: outputPageInfos) {
            if (info.pdfBackgroundPageNumber != npos) {
                auto page = background.getAllPages()[shownPages.size() + hiddenPages.size()];
                (info.hiddenBackground ? hiddenPages : shownPages).push_back(page);
            }
        }
        {
            std::set<QPDFObjGen> present;
            for (auto& page: background.getAllPages()) {
                present.insert(page.getObjGen());
            }
            for (auto& page: originalPages) {
                if (!present.count(page.getObjGen())) {
                    removed.push_back(page);
                    removedPages.insert(page.getObjGen());
                }
            }
        }
        removeBookmarks(background, removedPages);
        xoj::pdf::leaveOutPages(background, shownPages, removed, hiddenPages);

        // Prepare xobjects representing the pages in the overlay document
        std::vector<QPDFObjectHandle> overlaysAsXObjects;
        auto overlayPages = QPDFPageDocumentHelper(overlay).getAllPages();
        overlaysAsXObjects.reserve(overlayPages.size());
        for (auto&& p: overlayPages) {
            auto&& xobj = overlaysAsXObjects.emplace_back(p.getFormXObjectForPage());
            xobj.getDict().getKey("/Group").removeKey("/I");
        }

        std::vector<QPDFMatrix> overlayToPage(outputPageInfos.size());
        for (size_t n = 0, overlayPagesConsumed = 0; n < outputPageInfos.size(); n++) {
            const bool hasOverlay = outputPageInfos[n].hasOverlay;
            const size_t bgIndex = outputPageInfos[n].pdfBackgroundPageNumber;
            if (hasOverlay) {
                if (bgIndex != npos) {
                    auto page = QPDFPageObjectHelper(background.getAllPages()[n]);
                    // See qpdf/examples/pdf-overlay-page.cc

                    // Find a unique resource name for the new form XObject
                    QPDFObjectHandle resources = page.getAttribute("/Resources", true);
                    int min_suffix = 1;
                    std::string name = resources.getUniqueResourceName("/Fx", min_suffix);

                    auto localXObj = background.copyForeignObject(overlaysAsXObjects[overlayPagesConsumed]);

                    // Generate content to place the form XObject centered within destination page's trim box.
                    QPDFMatrix& m = overlayToPage[n];
                    std::string content =
                            page.placeFormXObject(localXObj, name, page.getCropBox().getArrayAsRectangle(), m);
                    if (!content.empty()) {
                        // Append the content to the page's content. Surround the original content with q...Q to
                        // the new content from the page's original content.
                        resources.mergeResources("<< /XObject << >> >>"_qpdf);
                        resources.getKey("/XObject").replaceKey(name, localXObj);
#if QPDF_MAJOR_VERSION > 11 || (QPDF_MAJOR_VERSION == 11 && QPDF_MINOR_VERSION >= 2)
                        page.addPageContents(background.newStream("q\n"), true);
                        page.addPageContents(background.newStream("\nQ\n" + content), false);
#else
                        page.addPageContents(QPDFObjectHandle::newStream(&background, "q\n"), true);
                        page.addPageContents(QPDFObjectHandle::newStream(&background, "\nQ\n" + content), false);
#endif
                    }
                } else {
                    // Simply insert the overlay as a page
                    if (n == 0) {
                        QPDFPageDocumentHelper(background).addPage(overlayPages[overlayPagesConsumed], true);
                    } else {
                        QPDFPageDocumentHelper(background)
                                .addPageAt(overlayPages[overlayPagesConsumed], false, background.getAllPages()[n - 1]);
                    }
                }
                overlayPagesConsumed++;
            }
        }

        // Links lead to pages: they all have to be in place
        const auto outputPages = background.getAllPages();
        for (size_t n = 0; n < outputPageInfos.size(); n++) {
            addLinks(background, outputPages.at(n), outputPages, outputPageInfos[n], overlayToPage[n]);
        }

        auto info = [&]() {
            auto trailer = background.getTrailer();
            if (trailer.hasKey("/Info")) {
                return trailer.getKey("/Info");
            }
            auto info = QPDFObjectHandle::newDictionary();
            trailer.replaceKey("/Info", info);
            return info;
        }();

        auto replaceKey = [&](const char* key, const std::string& val) {
            QPDFObjectHandle str = info.newString(val);
            str.makeDirect();
            info.replaceKey(key, str);
        };

        replaceKey("/Producer", (std::string(PROJECT_STRING) + " + QPDF " + QPDF_VERSION));
        replaceKey("/ModDate", createPDFDateStringForNow());

        // The file is ours: the writer does not say whether the last of it could be written
        std::unique_ptr<FILE, int (*)(FILE*)> out(g_fopen(char_cast(saveDestination.u8string().c_str()), "wb"),
                                                  &std::fclose);
        if (!out) {
            throw std::runtime_error(std::strerror(errno));
        }
        QPDFWriter writer(background);
        writer.setOutputFile("export", out.get(), false);
        writer.write();
        const bool failed = std::ferror(out.get()) != 0;
        if (std::fclose(out.release()) != 0 || failed) {
            throw std::runtime_error(std::strerror(errno));
        }
    } catch (const std::exception& e) {
        this->lastError = _("Error with overlay or final export:");
        this->lastError += std::string("\n") + e.what();
        return false;
    }
    return true;
}
#endif
