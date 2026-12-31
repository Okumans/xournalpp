/*
 * Xournal++
 *
 * Loads a .xoj / .xopp document
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>        // for size_t
#include <map>            // for map
#include <memory>         // for unique_ptr
#include <optional>       // for optional
#include <string>         // for string
#include <string_view>    // for string_view
#include <unordered_map>  // for unordered_map
#include <vector>         // for vector

#include <zip.h>  // for zip_t

#include "control/xojfile/DocumentBuilderInterface.h"  // for DocumentBuilderInterface
#include "model/BackgroundImage.h"                     // for BackgroundImage
#include "model/Document.h"                            // for Document
#include "model/DocumentHandler.h"                     // for DocumentHandler
#include "model/DocumentWrite.h"                       // for DocumentWrite
#include "model/PageRef.h"                             // for PageRef
#include "model/Shape.h"                               // for Shape
#include "model/Stroke.h"                              // for Stroke, StrokeTool,...
#include "util/Color.h"                                // for Color
#include "util/Rectangle.h"                            // for Rectangle
#include "util/Size.h"                                 // for Size

#include "filesystem.h"  // for path

class AudioAttachment;
class AudioElement;
class Image;
class Layer;
class LineStyle;
class PageType;
class Point;
class TexImage;
class Text;
class TextAlignment;
class Link;

namespace xoj::util {
class InputStream;
}


class LoadHandler: private DocumentBuilderInterface {
public:
    /**
     * @param errorMessages Either `nullptr` or a pointer to an empty vector of
     *                      strings to which non-fatal error messages that may
     *                      be relevant for the user will be appended. Error
     *                      messages written to that vector are also printed as
     *                      warnings to the console. The pointer must remain
     *                      valid until the LoadHandler object is destroyed.
     */
    LoadHandler(std::vector<std::string>* errorMessages = nullptr);
    ~LoadHandler() override;

public:
    /**
     * Load document located at `filepath`
     * @return A valid pointer to a `Document`
     * @exception Throws a `std::runtime_error` if a fatal error is encountered.
     */
    std::unique_ptr<Document> loadDocument(fs::path const& filepath);

    /**
     * Whether the existing file has the format of a notebook, whatever its name is. Only its beginning is read: a
     * notebook that is damaged further down counts as one.
     */
    static bool isNotebook(const fs::path& filepath);

    /**
     * The attached PDF file was not found.
     * Here "attached" refers to either a file in the zip archive, or a file in
     * the same directory as the document prefixed with the filename of the
     * document.
     */
    bool isAttachedPdfMissing() const;

    /** @return The name of the PDF background in case it was not found */
    const fs::path& getMissingPdfFilename() const;

    /** @return The version of the loaded file */
    int getFileVersion() const;

private:
    // interface for XmlParser
    void addDocument(std::u8string creator, int fileVersion) override;
    void finalizeDocument() override;
    void addPage(double width, double height) override;
    void finalizePage() override;
    void addAudioAttachment(const fs::path& filename) override;
    void setBgName(const std::string& name) override;
    void setBgSolid(const PageType& bg, Color color) override;
    void setBgPixmap(bool attach, const fs::path& filename) override;
    void setBgPixmapCloned(size_t pageNr) override;
    void setBgPdf(size_t pageno) override;
    void loadBgPdf(bool attach, const fs::path& filename) override;
    void addLayer(const std::optional<std::string_view>& name) override;
    void finalizeLayer() override;
    void setElementLink(std::string address) override;
    void setExtras(xoj::Extras extras) override;
    void setBgExtras(xoj::Extras extras) override;
    void addStroke(StrokeTool tool, Color color, double width, int fill, StrokeCapStyle capStyle,
                   const LineStyle& lineStyle, fs::path filename, size_t timestamp) override;
    void setStrokePoints(std::vector<Point> pointVector, bool hasPressure) override;
    void finalizeStroke() override;
    void addShape(std::unique_ptr<Shape> shape, fs::path filename, size_t timestamp) override;
    void setShapePoints(std::vector<xoj::util::Point<double>> pts) override;
    void addShapeLabel(std::string font, double size, Color color, std::optional<TextAlignment> align,
                       std::string styles) override;
    void setShapeLabelContents(std::string contents) override;
    void finalizeShape() override;
    void addText(std::string font, double size, xoj::util::Matrix matrix, Color color, std::optional<double> wrap,
                 std::optional<TextAlignment> align, bool justify, std::string styles, fs::path filename,
                 size_t timestamp, ShapeId id = 0) override;
    void setTextContents(std::string contents) override;
    void finalizeText() override;
    void addImageLegacy(double left, double top, double right, double bottom,
                        std::optional<xoj::util::Size<double>> size, ShapeId id = 0) override;
    void addImage(xoj::util::Matrix matrix, std::optional<xoj::util::Size<double>> size = std::nullopt,
                  ShapeId id = 0) override;
    void setImageData(std::string data) override;
    void setImageAttachment(const fs::path& filename) override;
    void finalizeImage() override;
    void addTexImageLegacy(double left, double top, double right, double bottom, std::string text,
                           std::optional<xoj::util::Size<double>> size, Color color = Colors::black,
                           ShapeId id = 0) override;
    void addTexImage(xoj::util::Matrix matrix, std::string text, Color color = Colors::black, ShapeId id = 0) override;
    void setTexImageData(std::string data) override;
    void setTexImageAttachment(const fs::path& filename) override;
    void finalizeTexImage() override;

    void addLink(TextAlignment align, std::string font, double size, xoj::util::Matrix matrix, Color color) override;
    void setLinkContent(std::string contents) override;
    void finalizeLink() override;

    /// `length` if it can be one; else `instead`, and the user is told of the damage
    double usableLength(double length, double instead);

    void logError(const std::string& error) override;

private:
    /// Adds a complete element to the current layer
    void addToLayer(ElementPtr element);
    /// Sets the `styles` of a text that has its contents. Returns whether all of them were valid.
    bool readStyles(Text& text, const std::string& styles);

    /**
     * Open a file for reading
     * If the file is a zip file, initializes `zipFp` for access to the other
     * files in the archive.
     * @return A pointer to an XML input stream, reading either directly from
     *          the gzip file, or from "content.xml" in the zip archive
     * @exception Throws a `std::runtime_error` if the file could not be opened
     *            or required contents could not be found.
     */
    std::unique_ptr<xoj::util::InputStream> openFile(fs::path const& filepath);

    /** Reset `zipFp`, closing the zip archive if it is open. */
    void closeFile() noexcept;

    /**
     * Parse the contents of `xmlContentStream`
     * The document will get built during this call.
     * @param xmlContentStream An InputStream reading from the XML file. It is
     *                         "consumed" and destroyed at function exit.
     * @exception Throws a `std::runtime_error` if the document is corrupted and
     *            cannot be loaded.
     */
    void parseXml(std::unique_ptr<xoj::util::InputStream> xmlContentStream);

    /**
     * Remove points of the current `stroke` that have an invalid pressure.
     * Splits up the stroke into valid segments and adds them to the layer,
     * except for the last one, which is left in `stroke`. If no pressure points
     * are valid, the stroke is removed entirely and `stroke` is reset.
     */
    void fixNullPressureValues(std::vector<Point> pressures);

    /**
     * Returns the contents of the zip attachment with the given filename, or
     * nullptr if there is no such file.
     */
    std::unique_ptr<std::string> readZipAttachment(fs::path const& filename);
    /// The image files next to the notebook which have been read, see Document::getImageSidecars()
    std::vector<fs::path> imageSidecars;

    /** Set audio attributes for `audio`, for any file type and file version. */
    void setAudioAttributes(AudioContent& audio, fs::path filename, size_t timestamp);

    /**
     * Get the absolute file path for external files such as background images
     * and PDFs. This function should not be called on the filename of an
     * attachment in the zip file format.
     */
    fs::path getAbsoluteFilepath(const fs::path& filename, bool attach) const;

private:
    fs::path xournalFilepath;

    bool parsingComplete;
    std::vector<std::string>* errorMessages;

    fs::path missingPdf;
    bool attachedPdfMissing;
    bool pdfFilenameParsed;

    std::u8string creator;
    int fileVersion;
    int minimalFileVersion;

    struct zip_deleter {
        void operator()(zip_t* ptr) noexcept { zip_close(ptr); }
    };
    using zip_wrapper = std::unique_ptr<zip_t, zip_deleter>;
    zip_wrapper zipFp;
    bool isGzFile;

    std::vector<PageRef> pages;

    /// Pages by their number in the file. Links can lead to pages that have not been read yet: those get their id in
    /// advance.
    class PagesInFile: public PageNumbers {
    public:
        std::optional<size_t> numberOf(PageId page) const override;
        std::optional<PageId> pageAt(size_t number) const override;
        std::optional<size_t> numberOfPdfPage(size_t pdfPage) const override;

    private:
        mutable std::unordered_map<size_t, PageId> ids;
    };
    PagesInFile pagesInFile;
    LinkTargetPtr elementLink;
    /// For what is added next
    xoj::Extras extras;
    std::unordered_map<fs::path, std::shared_ptr<const AudioAttachment>> audioFiles;
    /// The background images read so far, by (attached, name in the file): pages naming the same one share it
    std::map<std::pair<bool, fs::path>, BackgroundImage> backgroundImages;

    PageRef page;
    std::unique_ptr<Layer> layer;
    std::unique_ptr<Stroke> stroke;
    std::unique_ptr<Shape> shape;
    /// Label of `shape`, kept aside until the shape is complete (it may come before the points)
    std::unique_ptr<Text> shapeLabel;
    std::string shapeLabelStyles;
    /// A second <label> of the same shape is being read: its contents are dropped (the first label is kept)
    bool skippingShapeLabel = false;
    std::unique_ptr<Text> text;
    std::string textStyles;
    std::unique_ptr<Image> image;
    std::unique_ptr<TexImage> teximage;
    std::unique_ptr<Link> link;

    /// File format version <= 4 stores Image/TexImage's position as a rectangle to put the image into
    std::optional<xoj::util::Rectangle<double>> currentElementFrameLegacy;
    std::optional<xoj::util::Size<double>> currentElementNaturalSizeLegacy;

    DocumentHandler dHandler;
    std::unique_ptr<Document> doc;
    std::optional<DocumentWrite> write;  ///< for `doc`, which nobody else knows yet
};
