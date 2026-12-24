/*
 * Xournal++
 *
 * A live shape (rectangle, diamond, ellipse, line, arrow) on the document
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>   // for array
#include <memory>  // for unique_ptr
#include <mutex>   // for mutex
#include <vector>  // for vector

#include "util/Color.h"  // for Color
#include "util/Point.h"  // for Point

#include "AudioContent.h"      // for AudioContent
#include "Element.h"           // for Element, ElementPtr
#include "ShapeGeometry.h"     // for Frame, OutlinePath
#include "ShapeLabelLayout.h"  // for LabelBox
#include "ShapeTypes.h"        // for ShapeKind, ShapeStyle, ShapeId

class ObjectInputStream;
class ObjectOutputStream;
class ShapeContainer;
class Text;

class Shape: public Element, public AudioContent {
public:
    /// Rectangle, empty. Used by deserialisation and the loader
    Shape();
    Shape(const Shape& other);
    Shape& operator=(const Shape&) = delete;
    ~Shape() override;

    /// Both factories assign a fresh id
    static auto makeClosed(ShapeKind kind, const xoj::shape::Frame& frame, Color color, const ShapeStyle& style)
            -> std::unique_ptr<Shape>;
    static auto makeLinear(ShapeKind kind, std::vector<xoj::util::Point<double>> pts, Color color,
                           const ShapeStyle& style) -> std::unique_ptr<Shape>;

    ShapeKind getKind() const;
    bool isClosed() const;

    ShapeId getId() const;
    void setId(ShapeId id);
    ShapeId getBindingId() const override { return isClosed() ? id : 0; }
    void setBindingId(ShapeId newId) override { id = newId; }

    const xoj::shape::Frame& getFrame() const;
    /// Closed shapes only. A label that does not fit grows the frame height, see setLabel.
    void setFrame(const xoj::shape::Frame& frame);
    /// The frame this closed shape would have after scaling about (x0, y0) in a frame rotated by `rotation`,
    /// without forcing label growth.
    auto scaledFrame(double x0, double y0, double fx, double fy, double rotation) const -> xoj::shape::Frame;
    /// Whether this shape's label (if any) fits inside frame `f`. Always true without a label or for linear shapes.
    bool labelFits(const xoj::shape::Frame& f) const;

    /// The geometry of a closed or a linear shape, as setGeometry() takes it back
    ShapeGeometry getGeometry() const;
    /// Puts back exactly a geometry read from getGeometry(): no growth for a label, the label is laid out again.
    /// The shape must be of the kind the geometry was read from. For undo and for cancelling a gesture.
    void setGeometry(const ShapeGeometry& g);

    const std::vector<xoj::util::Point<double>>& getPoints() const;
    /// Linear shapes only
    void setPoints(std::vector<xoj::util::Point<double>> pts);

    /// What an end of a linear shape is bound to. Closed shapes always return an unbound binding.
    /// The binding does not move the end: xoj::shape::reroute() derives a bound end from its target.
    const ShapeBinding& getBinding(ShapeEnd end) const;
    /// Linear shapes only. A shape never binds both its ends to the same target: the caller makes sure of it.
    void setBinding(ShapeEnd end, ShapeBinding b);

    const ShapeStyle& getStyle() const;
    void setStyle(const ShapeStyle& style);

    void setColor(Color color) override;

    using OutlinePtr = std::shared_ptr<const std::vector<xoj::shape::OutlinePath>>;
    /// Immutable snapshot, cached and rebuilt lazily after any setter. Safe to keep and iterate while the shape
    /// changes.
    auto getOutline() const -> OutlinePtr;

    /// The label, or nullptr. Its position, wrap width and rotation are owned by the shape: it is laid out again
    /// whenever the geometry changes. Its alignment, font and colour are the caller's.
    const Text* getLabel() const;
    /// nullptr or an empty text removes the label. Lays the label out, and a closed shape whose label does not fit
    /// grows taller about its centre. The box never shrinks by itself, and the font is never scaled.
    void setLabel(std::unique_ptr<Text> label);
    /// While true ShapeView does not paint the label text (an editor paints it); the line of a linear shape stays
    /// cut around the label
    void setLabelInEditing(bool editing);
    bool isLabelInEditing() const;
    /// Where the label goes for the current geometry: the inner box of a closed shape, the midpoint of a linear
    /// one. Meaningful with or without a label.
    auto getLabelBox() const -> xoj::shape::LabelBox;

    const xoj::util::Point<double>& getOrigin() const override;

    void move(double dx, double dy) override;
    /// Closed shapes scale the visible frame. Resize drags clamp before scaling so labels still fit; growToFitLabel
    /// still runs here as a safety net (if a path bypasses the clamp, the invariant holds and only undo is
    /// approximate).
    void scale(double x0, double y0, double fx, double fy, double rotation, bool restoreLineWidth) override;
    void rotate(double x0, double y0, double th) override;
    /// Unlike scale(), the text of the label becomes larger or smaller as well
    void scaleWithPage(double factor) override;
    auto rememberGeometry() -> GeometryRestorer override;

    double distanceTo(double x, double y) const override;
    bool isInSelection(ShapeContainer* container) const override;

    auto clone() const -> ElementPtr override;

    bool hasLinks() const override;
    void keepLinks(const std::function<bool(const LinkTarget&)>& keep) override;

    void serialize(ObjectOutputStream& out) const override;
    void readSerialized(ObjectInputStream& in) override;

protected:
    void calcSize() const override;

private:
    void invalidate();
    /// Closed shapes: grows the frame height until the label fits
    void growToFitLabel();
    /// Sets the wrap width and the transformation of the label from the current geometry
    void placeLabel();

    ShapeId id = 0;
    ShapeKind kind = ShapeKind::Rectangle;
    xoj::shape::Frame frame{};
    std::vector<xoj::util::Point<double>> points{};
    /// Indexed by ShapeEnd; linear shapes only
    std::array<ShapeBinding, 2> bindings{};
    ShapeStyle style{};
    std::unique_ptr<Text> label;
    bool labelInEditing = false;

    mutable std::mutex outlineMutex;
    mutable OutlinePtr outline;
};
