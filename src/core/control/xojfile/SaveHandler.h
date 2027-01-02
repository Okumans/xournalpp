/*
 * Xournal++
 *
 * Saves a document
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>     // for uint64_t
#include <functional>  // for function
#include <memory>      // for unique_ptr, shared_ptr
#include <optional>
#include <string>         // for string
#include <unordered_map>  // for unordered_map
#include <unordered_set>  // for unordered_set
#include <vector>         // for vector

#include <cairo.h>  // for cairo_surface_t

#include "control/xml/XmlNode.h"    // for XmlNode
#include "model/BackgroundImage.h"  // for BackgroundImage
#include "model/PageRef.h"          // for PageRef
#include "model/ShapeTypes.h"       // for ShapeId
#include "util/PathUtil.h"          // for safeRenameFile

#include "ElementFormat.h"  // for FileTarget, SaveContext
#include "filesystem.h"     // for path

class ProgressListener;
class AudioAttachment;
class AudioContent;
class Document;
class Element;
namespace xoj {
class Extras;
}
class Layer;
class OutputStream;
class XmlImageNode;
class PageNumbers;

/// Writes a document into a file of the current format. How an element of each kind is written, its ElementFormat says
class SaveHandler: private xoj::xojfile::SaveContext {
public:
    SaveHandler();
    virtual ~SaveHandler() = default;

public:
    /// Prepare an XML tree corresponding to the document - Needs read-only access to the Document
    void prepareSave(const Document* doc, const fs::path& target);
    /**
     * The preview to write instead of the one the document had at prepareSave(), at the same place; nullptr for none.
     * For a preview which is rendered after the contents were built. Does not access the Document.
     */
    void setPreview(cairo_surface_t* preview);
    /// Asked before an attachment of the replaced file is removed: whether somebody else needs it by now
    void setKeepsFile(std::function<bool(const fs::path&)> keeps) { keepsFile = std::move(keeps); }
    /**
     * Writes the file to the given path. Does not access the Document instance
     * The attachments stored next to the file are named after the target given to prepareSave(). No existing file next
     * to it is overwritten: a changed attachment gets another name. To replace a saved notebook, use saveAndReplace().
     */
    void saveTo(const fs::path& filepath, ProgressListener* listener = nullptr);
    /**
     * Saves to `temp` and renames that over the target given to prepareSave(), so that the notebook and its attachments
     * change together: after a failure at any step, both are as before.
     * See Util::replaceFile() for `backup`, `rename`, and `retainBackup`.
     * If `beforeReplace` is provided and returns a non-empty string, replacement is aborted: `temp` and newly created
     * sidecars are removed and that string is returned without touching the target.
     * @return An empty string on success, else the error message.
     */
    std::string saveAndReplace(
            const fs::path& temp, const fs::path& backup, ProgressListener* listener = nullptr,
            const std::function<bool(const fs::path&, const fs::path&)>& rename = Util::safeRenameFile,
            bool retainBackup = false, const std::function<std::string()>& beforeReplace = {});
    /**
     * Writes the XML to the given stream. Does not access the Document instance with the following exception:
     * attached background images (and PDF) are written to disk. This is safe as long as we do not modify the background
     * images anywhere
     */
    void saveTo(OutputStream* out, ProgressListener* listener = nullptr);
    /// Update document information. Requires write access to the Document.
    void updateDocumentInfo(Document* doc);
    /// Store any newly pruned PDF bytes in the document cache without mutating image state (safe for autosave).
    void updatePrunedPdfCache(Document* doc) const;

    const std::string& getErrorMessage();
    /// What the user should know although the file is written, or an empty string. Known after prepareSave()
    const std::string& getWarningMessage() const { return this->warningMessage; }

protected:
    /// The value of the fileversion attribute written by writeHeader()
    virtual int fileFormatVersion() const;
    /// Whether this handler may emit a ZIP-packaged .xopp container when embedded PDFs are present.
    virtual bool allowZipContainer() const;
    /// Where the background PDF goes
    enum class PdfStorage {
        NONE,       ///< No page shows a PDF page
        LINK,       ///< Only the path is written: a PDF that is linked, or that is missing
        ZIP_ENTRY,  ///< Inside the .xopp
        SIDECAR     ///< Next to the file, for the formats that have no container
    };

    /// An attached background image, written once however many pages show it
    struct ImageInfo {
        BackgroundImage image;  ///< This is a wrapped shared pointer
        fs::path name;          ///< Of the attachment
        std::vector<XmlNode*> nodes;  ///< The <background> elements naming it
    };

    virtual void visitPage(XmlNode* root, ConstPageRef p, const Document* doc, int id, const fs::path& target);
    virtual void visitLayer(XmlNode* page, const Layer* l, const Document* doc);

    /// What the file being written can hold. The formats of the elements ask
    virtual xoj::xojfile::FileTarget fileTarget() const;
    /// Writes the tag(s) of an element of the layer with its extras, without its link
    void visitElement(XmlNode& layer, const Element& e);

    virtual void writeHeader();
    virtual void writeSolidBackground(XmlNode* background, ConstPageRef p);
    virtual void writeBackgroundName(XmlNode* background, ConstPageRef p);

protected:
    std::unique_ptr<XmlNode> root{};
    bool firstPdfPageVisited;
    int attachBgId;

    std::string errorMessage;
    std::string warningMessage;
    /// Of the unknown attributes written, to be compared with what loading keeps
    size_t extrasBytes = 0;
    /// Why the target of prepareSave() must not be written, empty if it may be
    std::string refusal;

    /// Ids of the bindable elements (closed shapes, non-empty Text) of the layer being written
    std::unordered_set<ShapeId> layerShapeTargets;
    /// Ids referenced by linear shapes' start/end bindings on this layer (only referenced <text> emit id=)
    std::unordered_set<ShapeId> referencedTargets;

    std::vector<ImageInfo> backgroundImages{};
    /// The image files which the notebook on disk named, see Document::getImageSidecars()
    std::vector<fs::path> previousImageSidecars;

    PdfStorage pdfStorage = PdfStorage::NONE;
    /// The file is a ZIP holding its attachments (a PDF, recordings), not gzipped XML with files next to it
    bool zipContainer = false;
    /// Something in the file has data of a plugin
    bool hasPluginData = false;
    /// The PDF bytes to write: only the referenced pages. Empty (with errorMessage set) upon failure.
    auto getPrunedPdf() -> std::shared_ptr<const std::string>;
    /// Writes the attached images, and the PDF for PdfStorage::SIDECAR, next to the target, and names them in the XML
    void writeSidecars();
    /**
     * Makes a file next to the target hold `data`, without touching one that holds something else: "<target>.bg_1.png",
     * or "<target>.bg_1_2.png" and so on.
     * @return The name after "<target>.", as written in the XML; empty upon failure
     */
    std::string writeSidecar(const std::string& stem, const std::string& extension, const std::string& data);
    /// Removes the files writeSidecars() made: the notebook naming them was not written
    void discardSidecars();
    /// Removes the earlier versions of the attachments: only once the notebook naming the new ones is in place
    void removeSupersededSidecars();
    /// Names the recordings stored in the document as entries of the .xopp, and lists them in the XML
    void packAudioAttachments(const Document* doc);
    void saveToZip(const fs::path& filepath, ProgressListener* listener);
    /// Writes the <background> of an image page, attaching the image or naming the file it is linked to
    void visitImageBackground(XmlNode* background, ConstPageRef p, const Document* doc, const fs::path& target);
    /// The image as PNG; empty upon failure
    std::string encodeImage(const ImageInfo& info);
    void appendError(const std::string& msg);

    struct Sidecar {
        std::string stem;
        std::string extension;
        std::string name;  ///< The one in use
    };
    std::vector<Sidecar> sidecars;
    std::vector<fs::path> createdSidecars;
    std::function<bool(const fs::path&)> keepsFile;  ///< See setKeepsFile()
    /// Images the document links: never removed, even if named like an attachment
    std::vector<fs::path> linkedImages;
    XmlNode* pdfBackgroundNode = nullptr;

    struct AudioEntry {
        std::u8string name;
        std::shared_ptr<const AudioAttachment> recording;
    };
    std::vector<AudioEntry> audioEntries;
    std::unordered_map<const AudioAttachment*, std::u8string> audioEntryNames;

    fs::path target;
    std::string previewPngBytes;
    /// The <preview> element, if the file is not a container, and where it goes among the children of the root
    XmlImageNode* previewNode = nullptr;
    size_t previewPosition = 0;
    std::shared_ptr<const std::string> pdfBytes;
    std::shared_ptr<const std::string> cachedPrunedPdf;
    std::shared_ptr<const std::string> newlyPrunedPdf;
    uint64_t pdfRevision = 0;
    std::string pdfPassword;
    /// The PDF pages in use, ascending: the page at position i becomes page i of the written PDF
    std::vector<size_t> referencedPdfPages;

private:
    // SaveContext
    const xoj::xojfile::FileTarget& file() const override { return this->content; }
    const PageNumbers& pages() const override;
    size_t pageNumber() const override { return this->currentPageNumber; }
    bool isBindTarget(ShapeId id) const override { return this->layerShapeTargets.contains(id); }
    bool isReferenced(ShapeId id) const override { return this->referencedTargets.contains(id); }
    void writeAudio(XmlNode& node, const AudioContent& audio) override;
    void writeExtras(XmlNode& node, const xoj::Extras& extras) override;
    void savePart(XmlNode& layer, const Element& part) override;
    /// To be called while prepareSave() runs: the target is not written, and `why` is the error message
    void refuse(const std::string& why) override;

    xoj::xojfile::FileTarget content;
    const Document* savedDocument = nullptr;  ///< While prepareSave() runs
    size_t currentPageNumber = 0;
    /// The ids of the kinds which could not be written, each named in the error message once
    std::unordered_set<std::string> unwritable;
};
