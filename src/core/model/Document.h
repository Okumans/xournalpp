/*
 * Xournal++
 *
 * The document
 *
 * All methods are unlocked, you need to lock the document before you change something and unlock after.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <atomic>         // for atomic
#include <cstddef>        // for size_t
#include <cstdint>        // for uint64_t
#include <memory>         // for unique_ptr, shared_ptr
#include <mutex>          // for mutex
#include <optional>       // for optional
#include <shared_mutex>   // for shared_mutex
#include <string>         // for string
#include <thread>         // for thread
#include <unordered_map>  // for unordered_map
#include <vector>         // for vector

#include <cairo.h>  // for cairo_surface_t
#include <glib.h>   // for gpointer, gsize

#include "pdf/base/XojPdfDocument.h"  // for XojPdfDocument
#include "pdf/base/XojPdfPage.h"      // for XojPdfPageSPtr
#include "util/FileFingerprint.h"     // for FileFingerprint
#include "util/PathUtil.h"            // for PathStorageMode
#include "util/raii/CairoWrappers.h"

#include "ElementInsertionPosition.h"  // for InsertionOrder, ElementPtr
#include "Extras.h"                    // for Extras
#include "LinkDestination.h"  // for TocEntry
#include "LinkTarget.h"       // for PageNumbers, PageId
#include "PageRef.h"          // for PageRef
#include "filesystem.h"       // for path

class DocumentHandler;
class ElementHolder;
class Layer;
class XojPdfBookmarkIterator;

class Document: public PageNumbers {
public:
    Document(DocumentHandler* handler);
    ~Document() override;

public:
    enum DocumentType { XOPP, XOJ, PDF };

    void setPdfAttributes(const fs::path& filename, bool attachToDocument);
    bool readPdf(const fs::path& filename, bool initPages, bool attachToDocument,
                 std::unique_ptr<std::string> data = {});
    /// @param filepath the PDF file the bytes stand for. Empty for a PDF which only exists within the document
    bool replacePdfBytes(std::shared_ptr<const std::string> bytes, const fs::path& filepath, bool attachToDocument);
    /// Ensures pdfBytes is populated (reading from pdfFilepath if legacy linked and bytes are empty).
    bool ensurePdfBytesLoaded();
    void resetPdf();
    /// Updates the page numbers which the bookmarks show
    void updateIndexPageNumbers();

    std::shared_ptr<const std::string> getPdfBytes() const;
    uint64_t getPdfRevision() const;
    std::string getPassword() const;
    std::shared_ptr<const std::string> getCachedPrunedPdf(uint64_t revision, const std::vector<size_t>& pages) const;
    void storeCachedPrunedPdf(uint64_t revision, std::vector<size_t> pages,
                              std::shared_ptr<const std::string> bytes) const;

    size_t getPageCount() const;
    size_t getPdfPageCount() const;
    XojPdfPageSPtr getPdfPage(size_t page) const;
    const XojPdfDocument& getPdfDocument() const;

    void insertPage(const PageRef& p, size_t position);
    void movePage(size_t oldPos, size_t newPos);
    void addPage(const PageRef& p);
    template <class InputIter>
    void addPages(InputIter first, InputIter last);
    PageRef getPage(size_t page) const;
    void deletePage(size_t pNr);

    static void setPageSize(PageRef p, double width, double height);
    static double getPageWidth(PageRef p);
    static double getPageHeight(PageRef p);

    size_t indexOf(const PageRef& page);

    /**
     * @return The last error message to show to the user
     */
    std::string getLastErrorMsg() const;

    /// The first page which shows this PDF page, or npos. The pages are asked each time: their backgrounds change
    /// without the document being told
    size_t findPdfPage(size_t pdfPage) const;

    // PageNumbers: the caller holds the document lock
    std::optional<size_t> numberOf(PageId page) const override;
    std::optional<PageId> pageAt(size_t number) const override;
    std::optional<size_t> numberOfPdfPage(size_t pdfPage) const override;

    Document& operator=(const Document& doc);

    /**
     * The document as it is now, for an output which reads it while this one is edited. The pages are copies (the bytes
     * of images and of the PDF are shared, as they never change in place) and keep their ids, so links resolve as here.
     * No window listens to it, and it holds no elements off its layers: see OutputSource.
     * The caller holds the lock.
     */
    std::unique_ptr<Document> copyForOutput() const;

    /// What the root tag of the file said that this version does not understand, see xoj::Extras
    const xoj::Extras& getExtras() const { return extras; }
    void setExtras(xoj::Extras value) { extras = std::move(value); }

    /**
     * Changes when the content is replaced: another file opened, a new document, the document closed. No two contents
     * share one. Whoever writes the document with the lock released compares it before touching the document again.
     */
    uint64_t getContentId() const;

    /// The image files next to the notebook at getFilepath() which it names, as this document wrote or read them
    const std::vector<fs::path>& getImageSidecars() const;
    void setImageSidecars(std::vector<fs::path> files);

    /// Whoever takes elements off a layer for a while, or changes them before it is final, registers,
    /// so that they are still written with the document.
    /// May be called with the document locked or not
    void addElementHolder(const ElementHolder* holder);
    void removeElementHolder(const ElementHolder* holder);
    /**
     * The elements of `layer`, bottom first: those on it, or what an ElementHolder has instead, and those it keeps for
     * the layer, at their depth.
     * @param copies keeps alive what comes from the holders
     */
    std::vector<const Element*> getElementsToSave(const Layer* layer, std::vector<ElementPtr>& copies) const;

    void setFilepath(fs::path filepath);
    fs::path getFilepath() const;
    /// What was on disk at getFilepath() when the document was last opened or saved, if known
    void setDiskFingerprint(std::optional<Util::FileFingerprint> fingerprint);
    const std::optional<Util::FileFingerprint>& getDiskFingerprint() const;
    /// Empty without a PDF, and for one read from within the document file: use hasPdf() to ask about the PDF itself
    fs::path getPdfFilepath() const;
    /// A PDF is loaded, or is expected at getPdfFilepath()
    bool hasPdf() const;
    /**
     * The file this document was made from (a picture, a template), if that is neither its own file nor its PDF. It is
     * only read: it names the document when that is first saved, and must never become getFilepath().
     */
    void setMadeFrom(fs::path file);
    fs::path getMadeFrom() const;
    /**
     * The files which the document reads what it shows from: a linked PDF or picture, and the attachments stored next
     * to a .xoj. Not what it has its own copy of. Nothing may be written there.
     */
    std::vector<fs::path> getNeededFiles() const;
    fs::path createSaveFoldername(const fs::path& lastSavePath) const;
    fs::path createSaveFilename(DocumentType type, std::u8string_view defaultSaveName,
                                std::u8string_view defaultPfdName = u8"") const;

    fs::path getEvMetadataFilename() const;

    const std::vector<TocEntry>& getContents() const;

    void setCreateBackupOnSave(bool backup);
    bool shouldCreateBackupOnSave() const;

    void clearDocument(bool destroy = false);

    bool isAttachPdf() const;

    xoj::util::CairoSurfaceSPtr getPreview() const;
    void setPreview(xoj::util::CairoSurfaceSPtr preview);

    void lock();
    void unlock();
    bool try_lock();
    /// Readers may lock a const document
    void lock_shared() const;
    void unlock_shared() const;
    bool try_lock_shared() const;

    inline Util::PathStorageMode getPathStorageMode() const { return pathStorageMode; }
    inline void setPathStorageMode(Util::PathStorageMode m) { pathStorageMode = m; }

private:
    void buildContentsModel();
    void freeTreeContentModel();
    void buildTreeContentsModel(std::vector<TocEntry>& entries, XojPdfBookmarkIterator* iter);
    /// Index from pdf page number to document page number
    using PageIndex = std::unordered_map<size_t, size_t>;
    static void fillPageLabels(std::vector<TocEntry>& entries, const PageIndex& index);

private:
    DocumentHandler* handler = nullptr;

    XojPdfDocument pdfDocument;
    std::shared_ptr<const std::string> pdfBytes;
    uint64_t pdfRevision = 0;

    struct PrunedPdfCache {
        uint64_t revision = 0;
        std::vector<size_t> pages;
        std::shared_ptr<const std::string> bytes;
    };
    mutable std::mutex prunedPdfCacheMutex;
    mutable PrunedPdfCache prunedPdfCache;

    uint64_t contentId = 0;
    std::vector<fs::path> imageSidecars;

    fs::path filepath;
    std::optional<Util::FileFingerprint> diskFingerprint;
    fs::path pdfFilepath;
    xoj::Extras extras;
    fs::path madeFrom;
    bool attachPdf = false;

    Util::PathStorageMode pathStorageMode = Util::PathStorageMode::AS_RELATIVE_PATH;

    /**
     *  Password: not handled yet
     */
    std::string password;

    std::string lastError;

    /// Not part of the content: operator= keeps them
    std::vector<const ElementHolder*> elementHolders;
    /// Protects the list, apart from the document's own lock: holders come and go while that is held
    mutable std::recursive_timed_mutex elementHoldersMutex;

    /**
     * The pages in the document
     */
    std::vector<PageRef> pages;

    /**
     * The bookmark contents model (table of contents tree)
     */
    std::vector<TocEntry> contents;

    /**
     *  create a backup before save
     */
    bool createBackupOnSave = false;

    /**
     * The preview for the file
     */
    xoj::util::CairoSurfaceSPtr preview;

    /**
     * The lock of the document
     */
    mutable std::shared_mutex documentLock;
    std::atomic<std::thread::id> exclusiveOwner{};
};

template <class InputIter>
void Document::addPages(InputIter first, InputIter last) {
    this->pages.insert(this->pages.end(), first, last);
    updateIndexPageNumbers();
}
