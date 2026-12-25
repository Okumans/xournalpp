/*
 * Xournal++
 *
 * Abstract interface for usage by the file parsers to be implemented by classes
 * constructing a Document.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "model/Extras.h"
#include "model/ShapeTypes.h"
#include "util/Color.h"
#include "util/Point.h"
#include "util/Size.h"

#include "filesystem.h"

class LineStyle;
class PageType;
class Shape;
class Point;
class StrokeCapStyle;
class StrokeTool;
class TextAlignment;

namespace xoj::util {
struct Matrix;
}  // namespace xoj::util

class DocumentBuilderInterface {
public:
    DocumentBuilderInterface() = default;
    virtual ~DocumentBuilderInterface() = default;

    /// What the tag of the next document, page, layer or element says that this version does not know (see
    /// xoj::Extras). Called before that is added.
    virtual void setExtras(xoj::Extras extras) = 0;
    /// The same for the background of the current page
    virtual void setBgExtras(xoj::Extras extras) = 0;
    virtual void addDocument(std::u8string creator, int fileVersion) = 0;
    virtual void finalizeDocument() = 0;
    virtual void addPage(double width, double height) = 0;
    virtual void finalizePage() = 0;
    virtual void addAudioAttachment(const fs::path& filename) = 0;
    virtual void setBgName(const std::string& name) = 0;
    virtual void setBgSolid(const PageType& bg, Color color) = 0;
    virtual void setBgPixmap(bool attach, const fs::path& filename) = 0;
    virtual void setBgPixmapCloned(size_t pageNr) = 0;
    virtual void setBgPdf(size_t pageno) = 0;
    virtual void loadBgPdf(bool attach, const fs::path& filename) = 0;
    virtual void addLayer(const std::optional<std::string_view>& name) = 0;
    virtual void finalizeLayer() = 0;
    /// The address the next element leads to (see linkFromAddress), empty if it is not a link. Called before the
    /// element is added.
    virtual void setElementLink(std::string address) = 0;
    virtual void addStroke(StrokeTool tool, Color color, double width, int fill, StrokeCapStyle capStyle,
                           const LineStyle& lineStyle, fs::path filename, size_t timestamp) = 0;
    virtual void setStrokePoints(std::vector<Point> pointVector, bool hasPressure) = 0;
    virtual void finalizeStroke() = 0;
    /// The shape is fully built except for the points of a linear shape (see setShapePoints())
    virtual void addShape(std::unique_ptr<Shape> shape, fs::path filename, size_t timestamp) = 0;
    virtual void setShapePoints(std::vector<xoj::util::Point<double>> pts) = 0;
    /// The label of the current shape (if any), in any order relative to the points. It is attached to the shape in
    /// finalizeShape(), once the geometry is complete. The alignment defaults to centred.
    virtual void addShapeLabel(std::string font, double size, Color color, std::optional<TextAlignment> align,
                               std::string styles) = 0;
    virtual void setShapeLabelContents(std::string contents) = 0;
    virtual void finalizeShape() = 0;
    virtual void addText(std::string font, double size, xoj::util::Matrix matrix, Color color,
                         std::optional<double> wrap, std::optional<TextAlignment> align, bool justify,
                         std::string styles, fs::path filename, size_t timestamp, ShapeId id = 0) = 0;
    virtual void setTextContents(std::string contents) = 0;
    virtual void finalizeText() = 0;
    virtual void addImageLegacy(double left, double top, double right, double bottom,
                                std::optional<xoj::util::Size<double>> size, ShapeId id = 0) = 0;
    virtual void addImage(xoj::util::Matrix matrix, std::optional<xoj::util::Size<double>> size = std::nullopt,
                          ShapeId id = 0) = 0;
    virtual void setImageData(std::string data) = 0;
    virtual void setImageAttachment(const fs::path& filename) = 0;
    virtual void finalizeImage() = 0;
    virtual void addTexImageLegacy(double left, double top, double right, double bottom, std::string text,
                                   std::optional<xoj::util::Size<double>> size, Color color = Colors::black,
                                   ShapeId id = 0) = 0;
    virtual void addTexImage(xoj::util::Matrix matrix, std::string text, Color color = Colors::black,
                             ShapeId id = 0) = 0;
    virtual void setTexImageData(std::string data) = 0;
    virtual void setTexImageAttachment(const fs::path& filename) = 0;
    virtual void finalizeTexImage() = 0;
    virtual void addLink(TextAlignment align, std::string font, double size, xoj::util::Matrix matrix, Color color) = 0;
    virtual void setLinkContent(std::string contents) = 0;
    virtual void finalizeLink() = 0;

    /**
     * Store an error for retrieval through `getErrorMessages()` and print it
     * to the console as a warning.
     */
    virtual void logError(const std::string& error) = 0;
};
