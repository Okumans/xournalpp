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

#include <cstdint>  // for uint64_t
#include <memory>   // for unique_ptr, shared_ptr
#include <optional>
#include <string>         // for string
#include <unordered_set>  // for unordered_set
#include <vector>         // for vector

#include "control/xml/XmlNode.h"    // for XmlNode
#include "model/BackgroundImage.h"  // for BackgroundImage
#include "model/PageRef.h"          // for PageRef
#include "model/ShapeTypes.h"       // for ShapeId
#include "util/Color.h"             // for Color

#include "filesystem.h"  // for path

class XmlPointNode;
class XmlImageNode;
class ProgressListener;
class AudioContent;
class Document;
class Image;
class Layer;
class OutputStream;
class Shape;
class Stroke;
class Text;

class SaveHandler {
public:
    SaveHandler();
    virtual ~SaveHandler() = default;

public:
    /// Prepare an XML tree corresponding to the document - Needs read-only access to the Document
    void prepareSave(const Document* doc, const fs::path& target);
    /**
     * Writes the file to the given path. Does not access the Document instance
     * The attachments stored next to the file are named after the target given to prepareSave(): the caller may write
     * elsewhere and move the file there afterwards.
     */
    void saveTo(const fs::path& filepath, ProgressListener* listener = nullptr);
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

    static std::string getColorStr(Color c, unsigned char alpha = 0xff);

    virtual void visitPage(XmlNode* root, ConstPageRef p, const Document* doc, int id, const fs::path& target);
    virtual void visitLayer(XmlNode* page, const Layer* l);
    virtual void visitImage(XmlImageNode* image, const Image* i);
    virtual void visitShape(XmlNode* layer, const Shape* s);
    /// For formats without shape support: writes the shape as plain strokes (via visitStroke)
    void visitShapeAsStrokes(XmlNode* layer, const Shape* s);
    virtual void visitStroke(XmlPointNode* stroke, const Stroke* s);
    void visitText(XmlNode* layer, const Text* t);

    /**
     * Export the fill attributes
     */
    virtual void visitStrokeExtended(XmlPointNode* stroke, const Stroke* s);

    virtual void writeHeader();
    virtual void writeSolidBackground(XmlNode* background, ConstPageRef p);
    virtual void writeAudio(XmlNode* node, const AudioContent& audio);
    virtual void writeBackgroundName(XmlNode* background, ConstPageRef p);

protected:
    std::unique_ptr<XmlNode> root{};
    bool firstPdfPageVisited;
    int attachBgId;

    std::string errorMessage;

    /// Ids of the bindable elements (closed shapes, non-empty Text) of the layer being written
    std::unordered_set<ShapeId> layerShapeTargets;
    /// Ids referenced by linear shapes' start/end bindings on this layer (only referenced <text> emit id=)
    std::unordered_set<ShapeId> referencedTargets;

    struct ImageInfo {
        BackgroundImage image;  ///< This is a wrapped shared pointer
        std::optional<fs::path> newPath;
        int newId;
    };
    std::vector<ImageInfo> backgroundImages{};

    PdfStorage pdfStorage = PdfStorage::NONE;
    /// The PDF bytes to write: only the referenced pages. Empty (with errorMessage set) upon failure.
    auto getPrunedPdf() -> std::shared_ptr<const std::string>;
    /// Writes the attached images, and the PDF for PdfStorage::SIDECAR, next to the target
    void writeSidecars();
    void saveToZip(const fs::path& filepath, ProgressListener* listener);
    void appendError(const std::string& msg);

    fs::path target;
    std::string previewPngBytes;
    std::shared_ptr<const std::string> pdfBytes;
    std::shared_ptr<const std::string> cachedPrunedPdf;
    std::shared_ptr<const std::string> newlyPrunedPdf;
    uint64_t pdfRevision = 0;
    std::string pdfPassword;
    /// The PDF pages in use, ascending: the page at position i becomes page i of the written PDF
    std::vector<size_t> referencedPdfPages;
};
