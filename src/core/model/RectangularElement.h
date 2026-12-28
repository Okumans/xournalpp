/*
 * Xournal++
 *
 * An element with a somewhat intrinsic rectangular shape
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "util/Matrix.h"
#include "util/Size.h"

#include "Element.h"

class RectangularElement: public Element {
protected:
    RectangularElement(ElementType type);

public:
    ~RectangularElement() override = default;
    RectangularElement(const RectangularElement& other);
    RectangularElement& operator=(const RectangularElement& other);
    RectangularElement(RectangularElement&&) = default;
    RectangularElement& operator=(RectangularElement&&) = default;

    inline const xoj::util::Point<double>& getOrigin() const override { return transformationMatrix.shift; }

    void move(double dx, double dy) override;
    void scale(double x0, double y0, double fx, double fy, double rotation, bool restoreLineWidth) override;
    void rotate(double x0, double y0, double th) override;
    auto rememberGeometry() const -> ElementGeometryPtr override;

    inline const xoj::util::Matrix& getTransformation() const { return transformationMatrix; }
    void setTransformation(const xoj::util::Matrix& m);

    /// Returns the distance between the element "as drawn" and the point (x,y)
    double distanceTo(double x, double y) const override;

    bool isInSelection(ShapeContainer* container) const override;

    void serialize(ObjectOutputStream& out) const override;
    void readSerialized(ObjectInputStream& in) override;
    bool hasPlace() const override;

    const xoj::util::Size<double>& getNaturalSize() const;

    ShapeId getId() const { return id; }
    void setId(ShapeId newId) { id = newId; }
    ShapeId getBindingId() const override { return id; }
    void setBindingId(ShapeId newId) override { id = newId; }

protected:
    struct NaturalSizeLater {};
    /// As the copy constructor, but leaves naturalSize to a subclass which guards it with a lock of its own
    RectangularElement(const RectangularElement& other, NaturalSizeLater):
            Element(other), transformationMatrix(other.transformationMatrix), id(other.id) {}

    /// Copies Element state, binding id, and transformationMatrix without touching naturalSize (thread-safe subclass
    /// locking).
    void copyTransformAndBoundsFrom(const RectangularElement& other) {
        this->Element::operator=(other);
        this->transformationMatrix = other.transformationMatrix;
        this->id = other.id;
    }

    /**
     * Matrix applied to the canvas before drawing the element - encodes various transformations
     * It always goes from the element's local coordinates to Page coordinates.
     */
    xoj::util::Matrix transformationMatrix;

    /**
     * Size of the rectangle of the element in element coordinates (i.e. before transformation)
     *
     * WARNING: In some cases, the element could go beyond or be smaller than its "natural size" (e.g. text overflowing)
     */
    mutable xoj::util::Size<double> naturalSize;

private:
    void copyNaturalSize(const RectangularElement& other) {
        copyCachedSize(other, [&] { this->naturalSize = other.naturalSize; });
    }

    ShapeId id = 0;
};
