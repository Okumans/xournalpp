#include "Document.h"

#include <algorithm>  // for find, find_if
#include <chrono>     // for seconds
#include <codecvt>    // for codecvt_utf8_utf16
#include <cstddef>
#include <ctime>  // for size_t, localtime, strf...
#include <fstream>
#include <iomanip>
#include <iterator>  // for distance
#include <locale>
#include <memory>
#include <sstream>
#include <string>  // for string
#include <string_view>
#include <unordered_map>
#include <utility>  // for move, pair

#include <glib-object.h>  // for g_object_unref, G_TYPE_...

#include "model/DocumentChangeType.h"         // for DOCUMENT_CHANGE_CLEARED
#include "model/DocumentHandler.h"            // for DocumentHandler
#include "model/PageRef.h"                    // for PageRef
#include "model/PageType.h"                   // for PageType
#include "pdf/base/XojPdfAction.h"            // for XojPdfAction
#include "pdf/base/XojPdfBookmarkIterator.h"  // for XojPdfBookmarkIterator
#include "util/Assert.h"                      // for xoj_assert
#include "util/PathUtil.h"                    // for clearExtensions
#include "util/PlaceholderString.h"           // for PlaceholderString
#include "util/SaveNameUtils.h"               // for parseFilename
#include "util/Util.h"                        // for npos
#include "util/glib_casts.h"                  // for wrap_v
#include "util/i18n.h"                        // for FS, _F
#include "util/raii/GObjectSPtr.h"            // for GObjectSPtr
#include "util/safe_casts.h"                  // for as_signed
#include "util/utf8_view.h"                   // for utf8

#include "BackgroundImage.h"  // for BackgroundImage
#include "DocumentWrite.h"    // for DocumentWrite
#include "ElementHolder.h"
#include "Layer.h"
#include "LinkDestination.h"  // for XojLinkDest, DOCUMENT_L...
#include "PageBackground.h"   // for PageBackground
#include "XojPage.h"          // for XojPage
#include "filesystem.h"       // for path

Document::Document(DocumentHandler* handler): handler(handler) {}

Document::~Document() { clearContent(); }

void Document::freeTreeContentModel() { this->contents.clear(); }

#ifndef NDEBUG
/// The documents which this thread has locked for reading, each as often as it has. Only for the assertions
static thread_local std::vector<const Document*> readHere;
#endif

void Document::noteReader() const {
#ifndef NDEBUG
    readHere.push_back(this);
#endif
}

void Document::lock() {
    // It would wait for itself: whoever has the lock hands its DocumentWrite on, and a reader lets go first
    xoj_assert(this->exclusiveOwner.load(std::memory_order_relaxed) != std::this_thread::get_id());
    xoj_assert(std::ranges::find(readHere, this) == readHere.end());
    this->documentLock.lock();
    noteOwner();
}
void Document::noteOwner() {
    this->exclusiveOwner.store(std::this_thread::get_id(), std::memory_order_relaxed);
    if (std::this_thread::get_id() == this->home) {
        ++this->version;
    }
}
void Document::unlock() {
    xoj_assert(this->exclusiveOwner.load(std::memory_order_relaxed) == std::this_thread::get_id());
    this->exclusiveOwner.store(std::thread::id{}, std::memory_order_relaxed);
    this->documentLock.unlock();
}
auto Document::try_lock() -> bool {
    if (this->documentLock.try_lock()) {
        noteOwner();
        return true;
    }
    return false;
}
void Document::lock_shared() const {
    xoj_assert(this->exclusiveOwner.load(std::memory_order_relaxed) != std::this_thread::get_id());
    this->documentLock.lock_shared();
    noteReader();
}
void Document::unlock_shared() const {
#ifndef NDEBUG
    if (const auto it = std::ranges::find(readHere, this); it != readHere.end()) {
        readHere.erase(it);
    }
#endif
    this->documentLock.unlock_shared();
}
auto Document::try_lock_shared() const -> bool {
    if (this->documentLock.try_lock_shared()) {
        noteReader();
        return true;
    }
    return false;
}

void Document::check(const DocumentWrite& write) const { xoj_assert(write.covers(this)); }

void Document::own(XojPage& page) const { page.setDocument(this); }

void Document::release(XojPage& page) const {
    // One which was handed to another document belongs to that one, see operator=
    if (page.getDocument() == this) {
        page.setDocument(nullptr);
    }
}

void Document::clear(const DocumentWrite& write) {
    check(write);
    clearContent();
}

void Document::clearContent() {
    this->preview.reset();
    for (const PageRef& page: this->pages) {
        release(*page);
    }
    this->pages.clear();
    freeTreeContentModel();

    static std::atomic<uint64_t> lastContentId{0};
    this->contentId = ++lastContentId;
    this->imageSidecars.clear();
    this->extras = {};

    this->filepath = fs::path{};
    this->diskFingerprint.reset();
    this->pdfFilepath = fs::path{};
    this->madeFrom = fs::path{};
    this->readFrom = fs::path{};
    this->readPartly = false;
    this->pdfBytes.reset();
    {
        std::lock_guard guard(this->prunedPdfCacheMutex);
        this->prunedPdfCache = {};
    }
}

/**
 * Returns the pageCount, this call don't need to be synchronized (if it's not critical, you may get wrong data)
 */
auto Document::getPageCount() const -> size_t { return this->pages.size(); }

auto Document::getPdfPageCount() const -> size_t { return pdfDocument.getPageCount(); }

auto Document::getContentId() const -> uint64_t { return this->contentId; }

auto Document::getImageSidecars() const -> const std::vector<fs::path>& { return this->imageSidecars; }

void Document::setImageSidecars(std::vector<fs::path> files) { this->imageSidecars = std::move(files); }

void Document::setFilepath(fs::path filepath) {
    if (this->filepath != filepath) {
        this->diskFingerprint.reset();
    }
    this->filepath = std::move(filepath);
}

auto Document::getFilepath() const -> fs::path { return filepath; }

void Document::setDiskFingerprint(std::optional<Util::FileFingerprint> fingerprint) {
    this->diskFingerprint = std::move(fingerprint);
}

auto Document::getDiskFingerprint() const -> const std::optional<Util::FileFingerprint>& {
    return this->diskFingerprint;
}

auto Document::getPdfFilepath() const -> fs::path { return pdfFilepath; }

auto Document::hasPdf() const -> bool { return (pdfBytes && !pdfBytes->empty()) || !pdfFilepath.empty(); }

void Document::setMadeFrom(fs::path file) { this->madeFrom = std::move(file); }

auto Document::getMadeFrom() const -> fs::path { return this->madeFrom; }

void Document::setReadFrom(fs::path file, bool partly) {
    this->readFrom = std::move(file);
    this->readPartly = partly;
}

auto Document::getReadFrom() const -> fs::path { return this->readFrom; }

auto Document::wasReadPartly() const -> bool { return this->readPartly; }

/// Whether the file is stored next to a notebook as a part of it: "<notebook>.xoj.bg.pdf" or "<notebook>.xopp.bg.pdf"
static bool isPdfAttachmentFile(const fs::path& pdf) {
    const fs::path notebook = pdf.stem().stem();  // Without ".bg.pdf"
    return notebook.extension() == ".xoj" || notebook.extension() == ".xopp";
}

auto Document::getNeededFiles() const -> std::vector<fs::path> {
    std::vector<fs::path> files = this->imageSidecars;
    // The original of a PDF which the notebook embeds is not needed any more
    const bool ownsPdf = this->attachPdf && this->pdfBytes && !this->pdfBytes->empty();
    if (!this->pdfFilepath.empty() && (!ownsPdf || isPdfAttachmentFile(this->pdfFilepath))) {
        files.push_back(this->pdfFilepath);
    }
    for (const auto& page: this->pages) {
        const BackgroundImage& image = page->getBackgroundImage();
        if (page->getBackgroundType().isImagePage() && !image.isAttached() && !image.getFilepath().empty()) {
            files.push_back(image.getFilepath());
        }
    }
    return files;
}

auto Document::createSaveFoldername(const fs::path& lastSavePath) const -> fs::path {
    if (!filepath.empty()) {
        return filepath.parent_path();
    }
    if (!pdfFilepath.empty()) {
        return pdfFilepath.parent_path();
    }
    if (!madeFrom.empty()) {
        return madeFrom.parent_path();
    }

    return lastSavePath;
}

/**
 * Preprocesses a format string to standardize date/time format specifiers.
 *
 * This function is necessary because different systems or libraries may use
 * non-standard or shorthand format specifiers (e.g., %F, %T, %V) for date/time formatting.
 * By converting these to widely supported specifiers (e.g., %Y-%m-%d, %H-%M-%S, %U),
 * it ensures compatibility and consistency across platforms and libraries.
 *
 * @param formatStr The input format string to preprocess.
 * @return The processed format string with standardized specifiers.
 */
static std::u8string preprocessFormatString(const std::u8string& formatStr) {
    std::u8string result;
    for (size_t i = 0; i < formatStr.size(); i++) {
        if (formatStr[i] != u8'%' || i + 1 == formatStr.size()) {
            result += formatStr[i];
            continue;
        }
        // Read in pairs, so that the "%%F" of a percent sign in a name is not taken for "%F"
        switch (const char8_t next = formatStr[++i]) {
            case u8'F':
                result += u8"%Y-%m-%d";
                break;
            case u8'T':
                result += u8"%H-%M-%S";
                break;
            case u8'V':
                result += u8"%U";
                break;
            default:
                result += u8'%';
                result += next;
        }
    }
    return result;
}

auto Document::createSaveFilename(DocumentType type, std::u8string_view defaultSaveName,
                                  std::u8string_view defaultPdfName) const -> fs::path {
    constexpr static std::wstring_view forbiddenChars = {L"\\/:*?\"<>|"};
    std::u8string wildcardString;
    if (type != Document::PDF) {
        if (!filepath.empty()) {
            // This can be any extension
            fs::path p = filepath.filename();
            Util::clearExtensions(p);
            return p;
        }
        if (!pdfFilepath.empty()) {
            fs::path p = pdfFilepath.filename();
            Util::clearExtensions(p, ".pdf");
            return p;
        }
        if (!madeFrom.empty()) {
            return madeFrom.stem();
        }
    } else if (!pdfFilepath.empty() && !(attachPdf && !filepath.empty())) {
        // A PDF which is part of a saved document does not name it: the document does
        wildcardString = SaveNameUtils::parseFilenameFromWildcardString(defaultPdfName, this->pdfFilepath.filename(),
                                                                        this->filepath.filename());
    } else if (!filepath.empty()) {
        wildcardString = SaveNameUtils::parseFilenameFromWildcardString(defaultPdfName, this->filepath.filename(),
                                                                        this->filepath.filename());
    } else if (!madeFrom.empty()) {
        wildcardString = SaveNameUtils::parseFilenameFromWildcardString(defaultPdfName, this->madeFrom.stem(),
                                                                        this->madeFrom.stem());
    }

    auto format_str = preprocessFormatString(wildcardString.empty() ? defaultSaveName.data() : wildcardString);

    std::wstring_convert<std::codecvt_utf8<wchar_t>> converter;
    auto format = converter.from_bytes(char_cast(format_str).data());

    // Todo (cpp20): use <format>
    std::wostringstream ss;
    time_t curtime = time(nullptr);
    ss << std::put_time(localtime(&curtime), format.c_str());
    auto filename = ss.str();
    // Todo (cpp20): use <ranges>
    for (auto& c: filename) {
        if ((c < 32 && c > 0) || c == 127 || forbiddenChars.find(c) != std::string::npos) {
            c = '_';
        }
    }

    auto fn2 = converter.to_bytes(filename);
    auto p = fs::path(xoj::util::utf8(fn2));

    Util::clearExtensions(p);
    return p;
}

auto Document::getPreview() const -> xoj::util::CairoSurfaceSPtr { return this->preview; }

void Document::setPreview(xoj::util::CairoSurfaceSPtr preview) { this->preview = std::move(preview); }

auto Document::getEvMetadataFilename() const -> fs::path {
    if (!this->filepath.empty()) {
        return this->filepath;
    }
    if (!this->pdfFilepath.empty()) {
        return this->pdfFilepath;
    }
    return fs::path{};
}

auto Document::isAttachPdf() const -> bool { return this->attachPdf; }

auto Document::findPdfPage(size_t pdfPage) const -> size_t {
    for (size_t i = 0; i < this->pages.size(); ++i) {
        const auto& p = this->pages[i];
        if (p->getBackgroundType().isPdfPage() && p->getPdfPageNr() == pdfPage) {
            return i;
        }
    }
    return npos;
}

auto Document::numberOf(PageId page) const -> std::optional<size_t> {
    const auto it = std::find_if(this->pages.begin(), this->pages.end(),
                                 [page](const PageRef& p) { return p && p->getId() == page; });
    return it == this->pages.end() ? std::nullopt : std::optional<size_t>(std::distance(this->pages.begin(), it));
}

auto Document::pageAt(size_t number) const -> std::optional<PageId> {
    return number < this->pages.size() ? std::optional<PageId>(this->pages[number]->getId()) : std::nullopt;
}

auto Document::numberOfPdfPage(size_t pdfPage) const -> std::optional<size_t> {
    const size_t page = findPdfPage(pdfPage);
    return page == npos ? std::nullopt : std::optional<size_t>(page);
}

void Document::buildTreeContentsModel(std::vector<TocEntry>& entries, XojPdfBookmarkIterator* iter) {
    do {
        XojPdfAction* action = iter->getAction();
        const std::string title = action->getTitle();
        if (title.empty()) {
            delete action;
            continue;
        }

        TocEntry entry;
        entry.title = title;
        entry.dest = *action->getDestination();
        entry.dest.setExpand(iter->isOpen());

        XojPdfBookmarkIterator* child = iter->getChildIter();
        if (child) {
            buildTreeContentsModel(entry.children, child);
            delete child;
        }

        entries.emplace_back(std::move(entry));
        delete action;
    } while (iter->next());
}

void Document::buildContentsModel() {
    freeTreeContentModel();

    XojPdfBookmarkIterator* iter = pdfDocument.getContentsIter();
    if (iter == nullptr) {
        // No Bookmarks
        return;
    }

    buildTreeContentsModel(this->contents, iter);
    delete iter;
}

auto Document::getContents() const -> const std::vector<TocEntry>& { return this->contents; }

void Document::fillPageLabels(std::vector<TocEntry>& entries, const PageIndex& index) {
    for (auto& entry: entries) {
        const auto page = index.find(entry.dest.getPdfPage());
        if (page != index.end()) {
            entry.pageNumber = std::to_string(page->second + 1);
        } else {
            entry.pageNumber.clear();
        }
        fillPageLabels(entry.children, index);
    }
}

void Document::updateIndexPageNumbers() {
    if (this->contents.empty()) {
        return;
    }
    // One pass over the pages instead of a findPdfPage() for each entry
    PageIndex index;
    for (size_t i = 0; i < this->pages.size(); ++i) {
        const auto& p = this->pages[i];
        if (p->getBackgroundType().isPdfPage()) {
            index.emplace(p->getPdfPageNr(), i);  // The first page which shows it
        }
    }
    fillPageLabels(this->contents, index);
}

void Document::setPdfAttributes(const fs::path& filename, bool attachToDocument) {
    this->pdfFilepath = filename;
    this->attachPdf = attachToDocument;
}

/// Unique across documents: a job that still works for the previous document must not hit the cache of the current one
static uint64_t nextPdfRevision() {
    static std::atomic<uint64_t> last{0};
    return ++last;
}

static std::shared_ptr<const std::string> readPdfFileBytes(const fs::path& filename) {
    std::error_code ec;
    if (filename.empty() || !fs::is_regular_file(filename, ec)) {
        return nullptr;
    }
    std::ifstream in(filename, std::ios::binary | std::ios::ate);
    if (!in) {
        return nullptr;
    }
    const auto endPos = in.tellg();
    if (endPos <= 0) {
        return nullptr;
    }
    auto bytes = std::make_shared<std::string>(static_cast<size_t>(endPos), '\0');
    in.seekg(0, std::ios::beg);
    if (!in.read(bytes->data(), static_cast<std::streamsize>(bytes->size()))) {
        return nullptr;
    }
    return bytes;
}

auto Document::readPdf(const fs::path& filename, bool initPages, bool attachToDocument,
                       std::unique_ptr<std::string> data) -> bool {
    if (!readPdf(DocumentWrite(*this), filename, initPages, attachToDocument, std::move(data))) {
        return false;
    }
    this->handler->fireDocumentChanged(DOCUMENT_CHANGE_PDF_BOOKMARKS);
    return true;
}

auto Document::readPdf(const DocumentWrite& write, const fs::path& filename, bool initPages, bool attachToDocument,
                       std::unique_ptr<std::string> data) -> bool {
    check(write);
    GError* popplerError = nullptr;

    std::shared_ptr<const std::string> newBytes;
    if (data != nullptr) {
        newBytes = std::make_shared<std::string>(std::move(*data));
        data.reset();
    } else {
        newBytes = readPdfFileBytes(filename);
    }

    bool loaded = false;
    if (newBytes) {
        loaded = pdfDocument.load(newBytes, password, &popplerError);
    } else {
        loaded = pdfDocument.load(filename, password, &popplerError);
    }

    if (!loaded) {
        if (popplerError) {
            lastError = FS(_F("Document not loaded! ({1}), {2}") % filename.u8string() % popplerError->message);
            g_error_free(popplerError);
        } else {
            lastError = FS(_F("Document not loaded! ({1}), {2}") % filename.u8string() % "");
        }
        return false;
    }

    this->pdfBytes = std::move(newBytes);
    this->pdfRevision = nextPdfRevision();
    {
        std::lock_guard guard(this->prunedPdfCacheMutex);
        this->prunedPdfCache = {};
    }
    this->pdfFilepath = filename;
    this->attachPdf = attachToDocument;
    lastError = "";

    if (initPages) {
        for (const PageRef& page: this->pages) {
            release(*page);
        }
        this->pages.clear();
        for (size_t i = 0; i < pdfDocument.getPageCount(); i++) {
            XojPdfPageSPtr page = pdfDocument.getPage(i);
            const auto& p = this->pages.emplace_back(
                    std::make_shared<XojPage>(page->getWidth(), page->getHeight(), PageBackground::ofPdfPage(i)));
            own(*p);
        }
    }

    buildContentsModel();
    updateIndexPageNumbers();
    return true;
}

auto Document::replacePdfBytes(std::shared_ptr<const std::string> bytes, const fs::path& filepath,
                               bool attachToDocument) -> bool {
    if (!bytes || bytes->empty()) {
        return false;
    }
    GError* popplerError = nullptr;
    if (!pdfDocument.load(bytes, password, &popplerError)) {
        if (popplerError) {
            lastError = FS(_F("Document not loaded! ({1}), {2}") % filepath.u8string() % popplerError->message);
            g_error_free(popplerError);
        }
        return false;
    }
    this->pdfBytes = std::move(bytes);
    this->pdfRevision = nextPdfRevision();
    {
        std::lock_guard guard(this->prunedPdfCacheMutex);
        this->prunedPdfCache = {};
    }
    this->pdfFilepath = filepath;
    this->attachPdf = attachToDocument;
    lastError = "";

    buildContentsModel();
    updateIndexPageNumbers();
    return true;
}

auto Document::ensurePdfBytesLoaded() -> bool {
    if (this->pdfBytes && !this->pdfBytes->empty()) {
        return true;
    }
    if (auto bytes = readPdfFileBytes(this->pdfFilepath)) {
        this->pdfBytes = std::move(bytes);
        this->pdfRevision = nextPdfRevision();
        return true;
    }
    return false;
}

auto Document::getPdfBytes() const -> std::shared_ptr<const std::string> { return this->pdfBytes; }

auto Document::getPdfRevision() const -> uint64_t { return this->pdfRevision; }

auto Document::getPassword() const -> std::string { return this->password; }

auto Document::getCachedPrunedPdf(uint64_t revision, const std::vector<size_t>& pages) const
        -> std::shared_ptr<const std::string> {
    std::lock_guard guard(this->prunedPdfCacheMutex);
    if (this->prunedPdfCache.revision == revision && this->prunedPdfCache.pages == pages) {
        return this->prunedPdfCache.bytes;
    }
    return nullptr;
}

void Document::storeCachedPrunedPdf(uint64_t revision, std::vector<size_t> pages,
                                    std::shared_ptr<const std::string> bytes) const {
    std::lock_guard guard(this->prunedPdfCacheMutex);
    this->prunedPdfCache = PrunedPdfCache{revision, std::move(pages), std::move(bytes)};
}

void Document::resetPdf() {
    pdfDocument.reset();
    pdfBytes.reset();
    std::lock_guard guard(this->prunedPdfCacheMutex);
    this->prunedPdfCache = {};
}

auto Document::getPageWidth(PageRef p) -> double { return p->getWidth(); }

auto Document::getPageHeight(PageRef p) -> double { return p->getHeight(); }

/**
 * @return The last error message to show to the user
 */
auto Document::getLastErrorMsg() const -> std::string { return lastError; }

void Document::deletePage(const DocumentWrite& write, size_t pNr) {
    check(write);
    auto it = this->pages.begin() + as_signed(pNr);
    release(**it);
    this->pages.erase(it);

    updateIndexPageNumbers();
}

void Document::insertPage(const DocumentWrite& write, const PageRef& p, size_t position) {
    check(write);
    this->pages.insert(this->pages.begin() + as_signed(position), p);
    own(*p);

    updateIndexPageNumbers();
}

void Document::insertPages(const DocumentWrite& write, const std::vector<PagePlace>& places) {
    check(write);
    std::vector<PageRef> result;
    result.reserve(this->pages.size() + places.size());
    auto old = this->pages.begin();
    for (const auto& [number, page]: places) {
        for (; result.size() < number && old != this->pages.end(); ++old) {
            result.push_back(std::move(*old));
        }
        result.push_back(page);
        own(*page);
    }
    std::move(old, this->pages.end(), std::back_inserter(result));
    this->pages = std::move(result);

    updateIndexPageNumbers();
}

void Document::deletePages(const DocumentWrite& write, const std::vector<PagePlace>& places) {
    check(write);
    auto place = places.begin();
    size_t kept = 0;
    for (size_t i = 0; i < this->pages.size(); ++i) {
        if (place != places.end() && place->number == i) {
            release(*this->pages[i]);
            ++place;
        } else if (const size_t to = kept++; to != i) {
            this->pages[to] = std::move(this->pages[i]);
        }
    }
    this->pages.resize(kept);

    updateIndexPageNumbers();
}

void Document::movePages(const DocumentWrite& write, const std::vector<std::pair<size_t, size_t>>& moves) {
    check(write);
    for (const auto& [oldPos, newPos]: moves) {
        changePlace(oldPos, newPos);
    }

    updateIndexPageNumbers();
}

void Document::movePage(const DocumentWrite& write, size_t oldPos, size_t newPos) {
    check(write);
    changePlace(oldPos, newPos);

    updateIndexPageNumbers();
}

void Document::changePlace(size_t oldPos, size_t newPos) {
    if (oldPos == newPos || oldPos >= this->pages.size() || newPos >= this->pages.size()) {
        return;
    }
    PageRef page = std::move(this->pages[oldPos]);
    if (oldPos < newPos) {
        for (size_t i = oldPos; i < newPos; ++i) {
            this->pages[i] = std::move(this->pages[i + 1]);
        }
    } else {
        for (size_t i = oldPos; i > newPos; --i) {
            this->pages[i] = std::move(this->pages[i - 1]);
        }
    }
    this->pages[newPos] = std::move(page);
}

void Document::addPage(const DocumentWrite& write, const PageRef& p) {
    check(write);
    this->pages.push_back(p);
    own(*p);

    updateIndexPageNumbers();
}

auto Document::indexOf(const PageRef& page) const -> size_t {
    const auto it = std::find(this->pages.begin(), this->pages.end(), page);
    return it == this->pages.end() ? npos : static_cast<size_t>(it - this->pages.begin());
}

auto Document::getPage(size_t page) const -> PageRef {
    if (getPageCount() <= page) {
        return nullptr;
    }
    if (page == npos) {
        return nullptr;
    }

    return this->pages[page];
}

auto Document::getPdfPage(size_t page) const -> XojPdfPageSPtr { return this->pdfDocument.getPage(page); }

auto Document::getPdfDocument() const -> const XojPdfDocument& { return this->pdfDocument; }

auto Document::operator=(const Document& doc) -> Document& {
    if (this == &doc) {
        return *this;
    }

    if (this->handler) {
        this->handler->fireDocumentChanged(DOCUMENT_CHANGE_CLEARED);
    }

    {
        const DocumentWrite write(*this);
        clear(write);

        // Copy PDF Document
        this->pdfDocument = doc.pdfDocument;
        this->pdfBytes = doc.pdfBytes;
        this->pdfRevision = doc.pdfRevision;
        {
            std::lock_guard guard(this->prunedPdfCacheMutex);
            this->prunedPdfCache = {};
        }

        this->password = doc.password;
        this->createBackupOnSave = doc.createBackupOnSave;
        this->pdfFilepath = doc.pdfFilepath;
        this->filepath = doc.filepath;
        this->diskFingerprint = doc.diskFingerprint;
        this->madeFrom = doc.madeFrom;
        this->readFrom = doc.readFrom;
        this->readPartly = doc.readPartly;
        this->pages = doc.pages;
        for (const PageRef& page: this->pages) {
            own(*page);
        }
        this->extras = doc.extras;
        this->imageSidecars = doc.imageSidecars;
        this->attachPdf = doc.attachPdf;
        this->pathStorageMode = doc.pathStorageMode;

        buildContentsModel();
        updateIndexPageNumbers();
    }

    if (this->handler) {
        this->handler->fireDocumentChanged(DOCUMENT_CHANGE_COMPLETE);
    }
    return *this;
}

auto Document::copyForOutput() const -> std::unique_ptr<Document> {
    auto copy = std::make_unique<Document>(nullptr);
    copy->pdfDocument = this->pdfDocument;
    copy->pdfBytes = this->pdfBytes;
    copy->pdfRevision = this->pdfRevision;
    {
        std::lock_guard guard(this->prunedPdfCacheMutex);
        copy->prunedPdfCache = this->prunedPdfCache;
    }
    copy->password = this->password;
    copy->contentId = this->contentId;
    copy->imageSidecars = this->imageSidecars;
    copy->extras = this->extras;
    copy->filepath = this->filepath;
    copy->diskFingerprint = this->diskFingerprint;
    copy->pdfFilepath = this->pdfFilepath;
    copy->madeFrom = this->madeFrom;
    copy->readFrom = this->readFrom;
    copy->readPartly = this->readPartly;
    copy->attachPdf = this->attachPdf;
    copy->pathStorageMode = this->pathStorageMode;
    copy->preview = this->preview;
    copy->contents = this->contents;

    // Saving this document names its images anew, for all who share them. Pages of the copy which share one still do:
    // that is how a file knows that it needs the image only once
    std::unordered_map<const void*, BackgroundImage> images;
    copy->pages.reserve(this->pages.size());
    for (const auto& page: this->pages) {
        XojPage& copied = *copy->pages.emplace_back(page->copyForOutput());
        if (const BackgroundImage& image = page->getBackgroundImage(); !image.isEmpty()) {
            auto& own = images.try_emplace(image.getIdentity()).first->second;
            if (own.isEmpty()) {
                own = image.withOwnName();
            }
            PageBackground background = page->getBackground();
            background.image = own;
            copied.setBackground(DocumentWrite::unshared(*copy), std::move(background));
        }
        copy->own(copied);
    }
    return copy;
}

void Document::setExtras(const DocumentWrite& write, xoj::Extras value) {
    check(write);
    this->extras = std::move(value);
}

void Document::setCreateBackupOnSave(bool backup) { this->createBackupOnSave = backup; }

auto Document::shouldCreateBackupOnSave() const -> bool { return this->createBackupOnSave; }

void Document::addElementHolder(const ElementHolder* holder) {
    std::lock_guard lock(this->elementHoldersMutex);
    this->elementHolders.push_back(holder);
}

void Document::removeElementHolder(const ElementHolder* holder) {
    std::lock_guard lock(this->elementHoldersMutex);
    std::erase(this->elementHolders, holder);
}

auto Document::getElementsToSave(const Layer* layer, std::vector<ElementPtr>& copies) const
        -> std::vector<const Element*> {
    std::vector<const Element*> elements;
    for (const Element* e: layer->getElementsView()) {
        elements.push_back(e);
    }
    // The emergency save of a crash comes here too and may not hang: after a second the list is read as it is
    std::unique_lock lock(this->elementHoldersMutex, std::chrono::seconds(1));
    for (const ElementHolder* holder: this->elementHolders) {
        // Lowest first, as Layer::insertElements() takes them
        for (auto&& [e, pos]: holder->copyHeldElements(layer)) {
            const bool onTop = pos < 0 || static_cast<size_t>(pos) >= elements.size();
            elements.insert(onTop ? elements.end() : elements.begin() + pos, e.get());
            copies.push_back(std::move(e));
        }
        for (auto&& [original, copy]: holder->copyReplacements(layer)) {
            const auto it = std::find(elements.begin(), elements.end(), original);
            if (it == elements.end()) {
                if (copy) {
                    elements.push_back(copy.get());  // Rather in the wrong place than lost
                }
            } else if (copy) {
                *it = copy.get();
            } else {
                elements.erase(it);
            }
            if (copy) {
                copies.push_back(std::move(copy));
            }
        }
    }
    return elements;
}
