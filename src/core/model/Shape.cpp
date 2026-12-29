#include "Shape.h"

#include <algorithm>  // for min, max
#include <array>      // for array
#include <cmath>      // for abs, sqrt, isfinite
#include <cstdint>    // for uint32_t
#include <limits>
#include <memory>    // for numeric_limits
#include <optional>  // for optional
#include <string>   // for string, to_string
#include <utility>  // for move, swap

#include "util/Assert.h"                            // for xoj_assert
#include "util/Matrix.h"                            // for Matrix
#include "util/Rectangle.h"                         // for Rectangle
#include "util/serializing/InputStreamException.h"  // for InputStreamException
#include "util/serializing/ObjectInputStream.h"     // for ObjectInputStream
#include "util/serializing/ObjectOutputStream.h"    // for ObjectOutputStream

#include "Font.h"   // for XojFont
#include "Point.h"  // for Point
#include "Text.h"   // for Text

using xoj::shape::Frame;
using xoj::shape::OutlinePath;
using P = xoj::util::Point<double>;

Shape::Shape(): Element(ELEMENT_SHAPE) {}

Shape::~Shape() = default;

Shape::Shape(const Shape& other):
        Element(other),
        AudioContent(other),
        id(other.id),
        kind(other.kind),
        frame(other.frame),
        points(other.points),
        bindings(other.bindings),
        style(other.style),
        label(other.label ? other.label->cloneText() : nullptr) {}

auto Shape::makeClosed(ShapeKind kind, const Frame& frame, Color color, const ShapeStyle& style)
        -> std::unique_ptr<Shape> {
    xoj_assert(isClosedKind(kind));
    auto s = std::make_unique<Shape>();
    s->kind = kind;
    s->frame = frame;
    s->style = style;
    s->Element::setColor(color);
    s->id = newShapeId();
    return s;
}

auto Shape::makeLinear(ShapeKind kind, std::vector<P> pts, Color color, const ShapeStyle& style)
        -> std::unique_ptr<Shape> {
    xoj_assert(!isClosedKind(kind));
    auto s = std::make_unique<Shape>();
    s->kind = kind;
    s->points = std::move(pts);
    s->style = style;
    s->Element::setColor(color);
    s->id = newShapeId();
    return s;
}

void Shape::invalidate() {
    // Note: placeLabel() below runs a Pango layout eagerly on every geometry change (moves included). Cheap for a
    // few shapes; revisit if moving many labelled shapes gets slow.
    // sizeMutex first (same order as calcSize -> getOutline), so that a concurrent ensureSizeCalculated can not
    // store sizeCalculated = true after this reset
    std::lock_guard<std::mutex> sizeLock(sizeMutex);
    {
        std::lock_guard<std::mutex> lock(outlineMutex);
        outline.reset();
    }
    placeLabel();
    sizeCalculated.store(false, std::memory_order_release);
}

auto Shape::getKind() const -> ShapeKind { return kind; }
bool Shape::isClosed() const { return isClosedKind(kind); }

auto Shape::getId() const -> ShapeId { return id; }
void Shape::setId(ShapeId newId) { id = newId; }

auto Shape::getFrame() const -> const Frame& { return frame; }
void Shape::setFrame(const Frame& f) {
    xoj_assert(isClosed());
    frame = f;
    growToFitLabel();
    invalidate();
}

auto Shape::scaledFrame(double x0, double y0, double fx, double fy, double rotation) const -> Frame {
    xoj_assert(isClosed());
    auto matrix = xoj::util::Matrix::TRANSLATION(x0, y0);
    matrix = matrix.rotate(rotation);
    matrix = matrix.scale(fx, fy);
    matrix = matrix.rotate(-rotation);
    matrix = matrix.translate(-x0, -y0);

    auto corners = xoj::shape::frameCorners(frame);
    for (auto& c: corners) {
        c = matrix * c;
    }
    if (fx * fy < 0) {
        // A mirror reverses the winding of the corners. Swap TL<->TR and BR<->BL to restore the
        // TL, TR, BR, BL order that fitFrame expects.
        std::swap(corners[0], corners[1]);
        std::swap(corners[2], corners[3]);
    }
    return xoj::shape::fitFrame(corners);
}

bool Shape::labelFits(const Frame& f) const {
    if (!label || !isClosed()) {
        return true;
    }
    const double wrap = xoj::shape::closedLabelBox(kind, f).wrapWidth;
    double textWidth = 0.0;
    double textHeight = 0.0;
    if (label->getWrap() == wrap) {
        textWidth = label->getEffectiveBounds().width;
        textHeight = label->getNaturalSize().height;
    } else {
        auto copy = label->cloneText();
        copy->setWrap(wrap);
        textWidth = copy->getEffectiveBounds().width;
        textHeight = copy->getNaturalSize().height;
    }
    const double needed = xoj::shape::heightToFit(kind, textHeight);
    return f.height + 1e-9 >= needed && textWidth <= wrap + 0.5;
}

auto Shape::getGeometry() const -> ShapeGeometry {
    ShapeGeometry g;
    if (isClosed()) {
        g.frame = frame;
    } else {
        g.points = points;
        g.bindings = bindings;
    }
    return g;
}

void Shape::setGeometry(const ShapeGeometry& g) {
    if (isClosed()) {
        frame = g.frame;
        invalidate();
    } else {
        setPoints(g.points);
        bindings = g.bindings;
    }
}

auto Shape::getPoints() const -> const std::vector<P>& { return points; }
void Shape::setPoints(std::vector<P> pts) {
    xoj_assert(!isClosed());
    points = std::move(pts);
    invalidate();
}

auto Shape::getBinding(ShapeEnd end) const -> const ShapeBinding& {
    static const ShapeBinding UNBOUND{};
    return isClosed() ? UNBOUND : bindings[static_cast<size_t>(end)];
}

void Shape::setBinding(ShapeEnd end, ShapeBinding b) {
    xoj_assert(!isClosed());
    xoj_assert(b.target == 0 || b.target != id);
    [[maybe_unused]] const auto other = static_cast<size_t>(end == ShapeEnd::Start ? ShapeEnd::End : ShapeEnd::Start);
    xoj_assert(b.target == 0 || points.size() >= 3 || b.target != bindings[other].target);
    if (isClosed()) {
        return;
    }
    bindings[static_cast<size_t>(end)] = b;
}

auto Shape::getStyle() const -> const ShapeStyle& { return style; }
void Shape::setStyle(const ShapeStyle& s) {
    style = s;
    invalidate();
}

void Shape::setColor(Color color) { Element::setColor(color); }

auto Shape::getLabel() const -> const Text* { return label.get(); }

bool Shape::hasLinks() const { return Element::hasLinks() || (label && label->hasLinks()); }

void Shape::keepLinks(const std::function<bool(const LinkTarget&)>& keep) {
    Element::keepLinks(keep);
    if (label) {
        label->keepLinks(keep);
    }
}

void Shape::setLabel(std::unique_ptr<Text> newLabel) {
    if (!newLabel || newLabel->getText().empty()) {
        label.reset();
    } else {
        label = std::move(newLabel);
        growToFitLabel();
    }
    invalidate();
}


auto Shape::getLabelBox() const -> xoj::shape::LabelBox {
    if (isClosed()) {
        return xoj::shape::closedLabelBox(kind, frame);
    }
    const auto outlinePtr = getOutline();
    return outlinePtr->empty() ? xoj::shape::LabelBox{{}, xoj::shape::LINEAR_LABEL_MAX_WIDTH, 0} :
                                 xoj::shape::linearLabelBox(outlinePtr->front());
}

void Shape::growToFitLabel() {
    if (!label || !isClosed()) {
        return;
    }
    const double wrap = xoj::shape::closedLabelBox(kind, frame).wrapWidth;
    if (label->getWrap() != wrap) {
        label->setWrap(wrap);
    }
    const double needed = xoj::shape::heightToFit(kind, label->getNaturalSize().height);
    if (frame.height < needed) {
        frame.height = needed;
    }
}

void Shape::placeLabel() {
    if (!label) {
        return;
    }
    const auto box = getLabelBox();
    if (label->getWrap() != box.wrapWidth) {
        label->setWrap(box.wrapWidth);
    }
    const double textHeight = label->getNaturalSize().height;
    label->setTransformation(xoj::util::Matrix::TRANSLATION(box.centre.x, box.centre.y)
                                     .rotate(box.angle)
                                     .translate(-box.wrapWidth / 2.0, -textHeight / 2.0));
}

auto Shape::getOutline() const -> OutlinePtr {
    std::lock_guard<std::mutex> lock(outlineMutex);
    if (!outline) {
        std::vector<OutlinePath> paths;
        if (isClosed()) {
            paths.push_back(xoj::shape::closedOutline(kind, frame, style.corners));
        } else {
            paths = xoj::shape::linearOutline(points, style.startHead, style.endHead, style.width, style.pathMode);
        }
        outline = std::make_shared<const std::vector<OutlinePath>>(std::move(paths));
    }
    return outline;
}

auto Shape::getOrigin() const -> const P& {
    if (isClosed()) {
        return frame.centre;
    }
    xoj_assert(!points.empty());
    return points.front();
}

void Shape::move(double dx, double dy) {
    if (isClosed()) {
        frame.centre.x += dx;
        frame.centre.y += dy;
    } else {
        for (auto& p: points) {
            p.x += dx;
            p.y += dy;
        }
    }
    invalidate();
}

void Shape::rotate(double x0, double y0, double th) {
    auto matrix = xoj::util::Matrix::TRANSLATION(x0, y0);
    matrix = matrix.rotate(th);
    matrix = matrix.translate(-x0, -y0);

    if (isClosed()) {
        frame.centre = matrix * frame.centre;
        frame.angle += th;
    } else {
        for (auto& p: points) {
            p = matrix * p;
        }
    }
    invalidate();
}

void Shape::scale(double x0, double y0, double fx, double fy, double rotation, bool restoreLineWidth) {
    const double fz = restoreLineWidth ? 1 : std::sqrt(std::abs(fx * fy));

    if (isClosed()) {
        frame = scaledFrame(x0, y0, fx, fy, rotation);
        // Safety net: resize drags clamp before scaling, so this only fires if a caller bypasses the clamp
        growToFitLabel();
    } else {
        auto matrix = xoj::util::Matrix::TRANSLATION(x0, y0);
        matrix = matrix.rotate(rotation);
        matrix = matrix.scale(fx, fy);
        matrix = matrix.rotate(-rotation);
        matrix = matrix.translate(-x0, -y0);
        for (auto& p: points) {
            p = matrix * p;
        }
    }
    style.width *= fz;
    invalidate();
}

void Shape::scaleWithPage(double factor) {
    for (auto* p: {&frame.centre.x, &frame.centre.y, &frame.width, &frame.height, &style.width}) {
        *p *= factor;
    }
    for (auto& p: points) {
        p.x *= factor;
        p.y *= factor;
    }
    style.lineStyle = style.lineStyle.scaled(factor);
    if (label) {
        auto runs = label->getStyleRuns();
        for (auto& run: runs) {
            run.font = Text::withSize(run.font, run.font.getSize() * factor);
        }
        label->setFont(Text::withSize(label->getFont(), label->getFontSize() * factor));
        label->setStyleRuns(std::move(runs));
        growToFitLabel();
    }
    invalidate();
}

class Shape::Geometry final: public ElementGeometry {
public:
    explicit Geometry(const Shape& s):
            geometry(s.getGeometry()), width(s.style.width), lineStyle(s.style.lineStyle), fonts(fontsOf(s)) {}

    void restore(Element& e) const override {
        auto& s = static_cast<Shape&>(e);
        s.style.width = this->width;
        s.style.lineStyle = this->lineStyle;
        if (s.label && this->fonts && this->fonts != fontsOf(s)) {
            s.label->setFont(this->fonts->font);
            s.label->setStyleRuns(this->fonts->runs);
        }
        s.setGeometry(this->geometry);
    }

    bool isOf(const Element& e) const override {
        const auto& s = static_cast<const Shape&>(e);
        return s.style.width == this->width && s.style.lineStyle == this->lineStyle &&
               s.getGeometry() == this->geometry && fontsOf(s) == this->fonts;
    }

private:
    struct LabelFonts {
        XojFont font;
        std::vector<Text::StyleRun> runs;
        bool operator==(const LabelFonts& o) const { return font == o.font && runs == o.runs; }
    };
    static std::optional<LabelFonts> fontsOf(const Shape& s) {
        if (!s.label) {
            return std::nullopt;
        }
        return LabelFonts{std::as_const(*s.label).getFont(), s.label->getStyleRuns()};
    }

    ShapeGeometry geometry;
    double width;
    LineStyle lineStyle;
    std::optional<LabelFonts> fonts;
};

auto Shape::rememberGeometry() const -> ElementGeometryPtr { return std::make_shared<Geometry>(*this); }

double Shape::distanceTo(double x, double y) const {
    const auto outlinePtr = getOutline();
    const auto& paths = *outlinePtr;
    const P p(x, y);
    if (isClosed() && style.fill && !paths.empty() && xoj::shape::containsPoint(paths[0], p)) {
        return 0.0;
    }
    return std::max(xoj::shape::distanceToOutline(paths, p) - style.width / 2.0, 0.0);
}

bool Shape::isInSelection(ShapeContainer* container) const {
    const auto outlinePtr = getOutline();
    for (const auto& path: *outlinePtr) {
        for (const auto& p: path.pts) {
            if (!container->contains(p.x, p.y)) {
                return false;
            }
        }
    }
    return true;
}

auto Shape::clone() const -> ElementPtr { return std::make_unique<Shape>(*this); }

void Shape::serialize(ObjectOutputStream& out) const {
    out.writeObject("Shape");

    this->Element::serialize(out);
    this->AudioContent::serialize(out);

    out.writeSizeT(static_cast<size_t>(id));
    out.writeInt(static_cast<int>(kind));

    out.writeDouble(frame.centre.x);
    out.writeDouble(frame.centre.y);
    out.writeDouble(frame.width);
    out.writeDouble(frame.height);
    out.writeDouble(frame.angle);

    out.writeData(points.data(), points.size(), sizeof(P));

    out.writeDouble(style.width);
    style.lineStyle.serialize(out);
    out.writeInt(style.fill ? 1 : 0);
    out.writeUInt(style.fill ? uint32_t(*style.fill) : 0U);
    out.writeInt(static_cast<int>(style.corners));
    out.writeInt(static_cast<int>(style.startHead));
    out.writeInt(static_cast<int>(style.endHead));
    out.writeInt(static_cast<int>(style.pathMode));
    out.writeDouble(style.opacity);

    // Ids are only meaningful with the other shapes of the same clipboard batch: see xoj::shape::remapIds
    for (const ShapeBinding& b: bindings) {
        out.writeSizeT(static_cast<size_t>(b.target));
    }

    out.writeInt(label ? 1 : 0);
    if (label) {
        label->serialize(out);
    }

    if (bindings[0].anchor || bindings[1].anchor) {
        out.writeObject("ShapeAnchors");
        for (const ShapeBinding& b: bindings) {
            out.writeInt(b.anchor ? 1 : 0);
            if (b.anchor) {
                out.writeDouble(b.anchor->x);
                out.writeDouble(b.anchor->y);
            }
        }
        out.endObject();
    }

    out.endObject();
}

auto Shape::hasPlace() const -> bool {
    if (!Point::isPlace(style.width, 0)) {
        return false;
    }
    if (isClosed()) {
        return frame.hasPlace();
    }
    return std::ranges::all_of(points, [](const auto& p) { return Point::isPlace(p.x, p.y); });
}

void Shape::readSerialized(ObjectInputStream& in) {
    in.readObject("Shape");

    this->Element::readSerialized(in);
    this->AudioContent::readSerialized(in);

    id = static_cast<ShapeId>(in.readSizeT());
    const int rawKind = in.readInt();
    if (rawKind < static_cast<int>(ShapeKind::Rectangle) || rawKind > static_cast<int>(ShapeKind::Arrow)) {
        throw InputStreamException("Invalid shape kind " + std::to_string(rawKind), __FILE__, __LINE__);
    }
    kind = static_cast<ShapeKind>(rawKind);

    frame.centre.x = in.readDouble();
    frame.centre.y = in.readDouble();
    frame.width = in.readDouble();
    frame.height = in.readDouble();
    frame.angle = in.readDouble();
    if (!frame.hasPlace()) {
        throw InputStreamException("A shape with a damaged frame", __FILE__, __LINE__);
    }

    in.readData(points);
    if (!std::ranges::all_of(points, [](const auto& p) { return Point::isPlace(p.x, p.y); })) {
        throw InputStreamException("A shape with damaged coordinates", __FILE__, __LINE__);
    }
    if (!isClosed() && points.size() < 2) {
        throw InputStreamException("A linear shape needs at least 2 points, got " + std::to_string(points.size()),
                                   __FILE__, __LINE__);
    }

    style.width = in.readDouble();
    if (!(style.width > 0.0) || !std::isfinite(style.width)) {
        style.width = ShapeStyle().width;
    }
    style.lineStyle.readSerialized(in);
    const bool hasFill = in.readInt() != 0;
    const Color fill(in.readUInt());
    style.fill = hasFill ? std::optional<Color>(fill) : std::nullopt;
    // The remaining values only change the look: fall back to the defaults if they are out of range
    const ShapeStyle defaults;
    const int corners = in.readInt();
    style.corners =
            corners >= static_cast<int>(ShapeCorners::Sharp) && corners <= static_cast<int>(ShapeCorners::Round) ?
                    static_cast<ShapeCorners>(corners) :
                    defaults.corners;
    const auto readHead = [&](ArrowHead fallback) {
        const int head = in.readInt();
        return head >= static_cast<int>(ArrowHead::None) && head <= static_cast<int>(ArrowHead::Bar) ?
                       static_cast<ArrowHead>(head) :
                       fallback;
    };
    style.startHead = readHead(defaults.startHead);
    style.endHead = readHead(defaults.endHead);
    const int pathMode = in.readInt();
    style.pathMode = pathMode >= static_cast<int>(PathMode::Sharp) && pathMode <= static_cast<int>(PathMode::Curved) ?
                             static_cast<PathMode>(pathMode) :
                             defaults.pathMode;
    style.opacity = clampShapeOpacity(in.readDouble());

    // Only a linear shape binds, never to itself, and a 2-point shape never has both ends on the same target
    bindings = {};
    for (size_t end = 0; end < bindings.size(); ++end) {
        const auto target = static_cast<ShapeId>(in.readSizeT());
        if (isClosed() || target == id || (end == 1 && points.size() < 3 && target == bindings[0].target)) {
            continue;
        }
        bindings[end].target = target;
    }

    label.reset();
    if (in.readInt() != 0) {
        auto text = std::make_unique<Text>();
        text->readSerialized(in);
        // The label is only a look: fall back to the defaults for a font that can not be used
        const XojFont fallback = Text().getFont();
        const XojFont& font = text->getFont();
        if (font.getName().empty() || !std::isfinite(font.getSize()) || font.getSize() <= 0 ||
            font.getSize() > xoj::shape::MAX_LABEL_FONT_SIZE) {
            text->setFont(fallback);
        }
        if (!text->getText().empty()) {
            label = std::move(text);
        }
    }

    if (in.nextObjectIs("ShapeAnchors")) {
        in.readObject("ShapeAnchors");
        for (size_t end = 0; end < bindings.size(); ++end) {
            const bool hasAnchor = in.readInt() != 0;
            if (hasAnchor) {
                const double ax = in.readDouble();
                const double ay = in.readDouble();
                if (bindings[end].target != 0 && std::isfinite(ax) && std::isfinite(ay)) {
                    bindings[end].anchor = P{ax, ay};
                }
            }
        }
        in.endObject();
    }

    in.endObject();
    // The position is derived from the geometry, never trusted from the stream
    invalidate();
}

auto Shape::alignRole() const -> AlignRole {
    const bool attached =
            !isClosed() && (getBinding(ShapeEnd::Start).target != 0 || getBinding(ShapeEnd::End).target != 0);
    return {attached ? AlignRole::Kind::FOLLOWS : AlignRole::Kind::MOVES};
}

void Shape::calcSize() const {
    double minX = std::numeric_limits<double>::max(), minY = minX;
    double maxX = std::numeric_limits<double>::lowest(), maxY = maxX;
    bool any = false;
    const auto outlinePtr = getOutline();
    for (const auto& path: *outlinePtr) {
        for (const auto& p: path.pts) {
            any = true;
            minX = std::min(minX, p.x);
            minY = std::min(minY, p.y);
            maxX = std::max(maxX, p.x);
            maxY = std::max(maxY, p.y);
        }
    }
    if (!any) {
        Element::boundingBox = xoj::util::Rectangle<double>{};
        Element::snappedBounds = xoj::util::Rectangle<double>{};
        return;
    }
    const double half = style.width / 2.0;
    Element::snappedBounds = xoj::util::Rectangle<double>(minX, minY, maxX - minX, maxY - minY);
    Element::boundingBox = xoj::util::Rectangle<double>(minX - half, minY - half, maxX - minX + style.width,
                                                        maxY - minY + style.width);
    if (label) {
        // The text can stick out of the outline (a long word, a label on a line)
        Element::boundingBox.unite(label->getBoundingBox());
    }
}
