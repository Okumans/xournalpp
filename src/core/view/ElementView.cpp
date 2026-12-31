#include <array>    // for array
#include <atomic>   // for atomic
#include <cstddef>  // for size_t

#include "model/Element.h"  // for Element, ElementType
#include "model/Image.h"     // for Image
#include "model/Link.h"      // for Link
#include "model/Shape.h"     // for Shape
#include "model/Stroke.h"    // for Stroke
#include "model/TexImage.h"  // for TexImage
#include "model/Text.h"      // for Text
#include "util/Assert.h"     // for xoj_assert_message

#include "ElementPainter.h"  // for ElementPainter
#include "HoverHighlight.h"  // for BoxHoverHighlight, HoverHighlight
#include "ImageView.h"       // for ImageView
#include "LinkView.h"        // for LinkView
#include "ShapeView.h"       // for ShapeView
#include "StrokeView.h"      // for StrokeView
#include "TexImageView.h"    // for TexImageView
#include "TextView.h"        // for TextView
#include "View.h"            // for ElementView, view

using namespace xoj::view;

namespace {
/// A painter which draws with a view on the stack
template <class View, class T>
class ViewPainter: public ElementPainter {
public:
    void draw(const Element& e, const Context& ctx) const override { View(static_cast<const T*>(&e)).draw(ctx); }
};

class ShapePainter final: public ViewPainter<ShapeView, Shape> {
public:
    std::unique_ptr<HoverHighlight> hoverHighlight(const Element& e) const override {
        return ShapeView::createHoverHighlight(static_cast<const Shape&>(e));
    }
    bool drawnAnewWhenResized(const Element&) const override { return true; }
};

constexpr std::size_t MOST_TYPES = 16;
/// The painters by the type of the element. A new kind calls registerPainter()
struct Table: std::array<std::atomic<const ElementPainter*>, MOST_TYPES> {
    Table() {
        static const ViewPainter<StrokeView, Stroke> stroke;
        static const ViewPainter<ImageView, Image> image;
        static const ViewPainter<TexImageView, TexImage> formula;
        static const ViewPainter<TextView, Text> text;
        static const ViewPainter<LinkView, Link> link;
        static const ShapePainter shape;
        for (auto& painter: *this) {
            painter = nullptr;
        }
        auto& painters = *this;
        painters[ELEMENT_STROKE] = &stroke;
        painters[ELEMENT_IMAGE] = &image;
        painters[ELEMENT_TEXIMAGE] = &formula;
        painters[ELEMENT_TEXT] = &text;
        painters[ELEMENT_LINK] = &link;
        painters[ELEMENT_SHAPE] = &shape;
    }
};
Table& table() {
    static Table painters;
    return painters;
}
}  // namespace

std::unique_ptr<HoverHighlight> ElementPainter::hoverHighlight(const Element& e) const {
    return std::make_unique<BoxHoverHighlight>(e.getSelectionBounds());
}

xoj::util::Registration xoj::view::registerPainter(ElementType type, const ElementPainter& painter) {
    const auto index = static_cast<std::size_t>(type);
    const ElementPainter* none = nullptr;
    if (index >= MOST_TYPES || !table()[index].compare_exchange_strong(none, &painter)) {
        xoj_assert_message(false, "registerPainter: the type has one already, or is too large");
        return {};
    }
    return xoj::util::Registration([index] { table()[index] = nullptr; });
}

const ElementPainter* xoj::view::findPainter(const Element& e) {
    const auto type = static_cast<std::size_t>(e.getType());
    return type < MOST_TYPES ? table()[type].load(std::memory_order_acquire) : nullptr;
}

void ElementView::drawElement(const Element* e, const Context& ctx) {
    if (!e) {
        return;
    }
    const ElementPainter* painter = findPainter(*e);
    xoj_assert_message(painter, "ElementView::drawElement: an element of a kind without a painter");
    if (painter) {
        painter->draw(*e, ctx);
    }
}

std::unique_ptr<HoverHighlight> ElementView::createHoverHighlight(const Element* e) {
    const ElementPainter* painter = e ? findPainter(*e) : nullptr;
    return painter ? painter->hoverHighlight(*e) : nullptr;
}
