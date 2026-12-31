/*
 * Xournal++
 *
 * A kind of element which the program does not have: registered here and nowhere else, it is drawn, arrows bind to it,
 * undo steps keep it and an export shows it.
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>

#include <cairo.h>
#include <gtest/gtest.h>

#include "control/OutputSource.h"
#include "control/exportformat/PngExportFormat.h"
#include "control/interaction/BindCandidate.h"
#include "control/jobs/ImageExport.h"
#include "control/jobs/ProgressListener.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/Layer.h"
#include "model/RectangularElement.h"
#include "model/Shape.h"
#include "model/ShapeBinding.h"
#include "model/XojPage.h"
#include "model/kinds/ElementKind.h"
#include "undo/ElementSteps.h"
#include "undo/PropertyUndoAction.h"
#include "undo/UndoRedoHandler.h"
#include "view/ElementPainter.h"
#include "view/HoverHighlight.h"
#include "view/LayerView.h"
#include "view/View.h"

#include "AllElementKinds.h"
#include "DocumentEdit.h"
#include "TempDir.h"
#include "filesystem.h"

namespace {
using namespace xoj::kinds;

/// A type which no kind of the program has
constexpr auto STAMP = static_cast<ElementType>(13);
constexpr double WIDTH = 60;
constexpr double HEIGHT = 40;

class Stamp final: public RectangularElement {
public:
    Stamp(): RectangularElement(STAMP) {}
    ElementPtr clone() const override { return std::make_unique<Stamp>(*this); }
    void calcSize() const override {
        naturalSize = {WIDTH, HEIGHT};
        boundingBox = {transformationMatrix.shift.x, transformationMatrix.shift.y, WIDTH, HEIGHT};
        snappedBounds = boundingBox;
    }
};

constexpr Property STAMP_PROPERTIES[] = {
        {.name = name::COLOR,
         .type = ValueType::COLOR,
         .get = [](const Element& e) -> PropertyValue { return e.getColor(); },
         .set =
                 [](Element& e, const PropertyValue& v) {
                     const auto* c = std::get_if<Color>(&v);
                     return c && (e.setColor(*c), true);
                 },
         .undoText = "Change color"},
};

class StampKind final: public ElementKind {
public:
    std::string_view id() const override { return "stamp"; }
    std::string undoText(UndoVerb) const override { return "Put stamp"; }
    std::span<const Property> properties() const override { return STAMP_PROPERTIES; }
    std::optional<xoj::shape::BindTargetGeometry> bindTarget(const Element& e) const override {
        const auto& stamp = static_cast<const Stamp&>(e);
        return xoj::shape::rectBindTarget(stamp.getId(), stamp.getTransformation(), {0, 0, WIDTH, HEIGHT}, 0.0);
    }
};

class StampPainter final: public xoj::view::ElementPainter {
public:
    void draw(const Element& e, const xoj::view::Context& ctx) const override {
        const auto& box = e.getBoundingBox();
        const Color c = e.getColor();
        cairo_set_source_rgb(ctx.cr, c.red / 255., c.green / 255., c.blue / 255.);
        cairo_rectangle(ctx.cr, box.x, box.y, box.width, box.height);
        cairo_fill(ctx.cr);
    }
};

class SilentListener final: public ProgressListener {
public:
    void setMaximumState(size_t) override {}
    void setCurrentState(size_t) override {}
};

/// The pixel as 0xrrggbb
uint32_t pixel(cairo_surface_t* surface, int x, int y) {
    cairo_surface_flush(surface);
    const auto* row = cairo_image_surface_get_data(surface) + y * cairo_image_surface_get_stride(surface);
    return reinterpret_cast<const uint32_t*>(row)[x] & 0xffffffU;
}
}  // namespace

TEST(NewElementKindTest, everyKindOfTheProgramHasAPainter) {
    for (const auto& element: xoj::test::allElementKinds()) {
        EXPECT_NE(xoj::view::findPainter(*element), nullptr) << kindOf(*element).id();
    }
}

TEST(NewElementKindTest, oneRegisteredHereIsDrawnBoundSteppedAndExported) {
    static const StampKind kind;
    static const StampPainter painter;
    const auto registeredKind = registerKind(STAMP, kind);
    const auto registeredPainter = xoj::view::registerPainter(STAMP, painter);

    DocumentHandler handler;
    Document doc(&handler);
    auto page = std::make_shared<XojPage>(300.0, 200.0);
    doc.addPage(xoj::test::writeTo(doc), page);
    Layer* layer = page->getSelectedLayer();
    UndoRedoHandler undoRedo(doc, nullptr);

    auto made = std::make_unique<Stamp>();
    made->setId(0x3001);
    made->setColor(Color(0xffcc0000U));
    made->move(150, 80);
    Element* stamp = xoj::undo::insertAsStep(doc, undoRedo, page, *layer, std::move(made));
    EXPECT_EQ(undoRedo.undoDescription().find("Undo: Put stamp"), 0U) << undoRedo.undoDescription();

    // An arrow finds it under the pointer and stays at its outline, also after it has moved
    const auto found = xoj::interaction::findBindCandidate(*layer, 165, 100, 1.0, nullptr, 0, {20, 100});
    ASSERT_TRUE(found);
    EXPECT_EQ(found->target, stamp);
    auto arrow = Shape::makeLinear(ShapeKind::Arrow, {{20, 100}, {180, 100}}, Colors::black, ShapeStyle{});
    arrow->setBinding(ShapeEnd::End, {found->targetId, std::nullopt});
    Shape* bound = arrow.get();
    layer->addElement(xoj::test::writeTo(*layer), std::move(arrow));
    xoj::shape::rerouteBindings(*layer);
    EXPECT_NEAR(bound->getPoints().back().x, 150 - xoj::shape::BINDING_GAP, 0.01);
    stamp->move(30, 0);
    xoj::shape::rerouteBindings(*layer);
    EXPECT_NEAR(bound->getPoints().back().x, 180 - xoj::shape::BINDING_GAP, 0.01);

    // Its box shows that the pointer is over it
    EXPECT_NE(xoj::view::ElementView::createHoverHighlight(stamp), nullptr);

    // A step of its property
    auto step = std::make_unique<PropertyUndoAction>(page);
    ASSERT_TRUE(step->set(*stamp, name::COLOR, Color(0xff0000ccU)));
    undoRedo.addUndoAction(std::move(step));
    undoRedo.undo();
    EXPECT_EQ(stamp->getColor(), Color(0xffcc0000U));
    undoRedo.redo();
    EXPECT_EQ(stamp->getColor(), Color(0xff0000ccU));

    // Drawn with the layer
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 300, 200);
    cairo_t* cr = cairo_create(surface);
    xoj::view::LayerView(layer).draw(xoj::view::Context::createDefault(cr, CAIRO_OPERATOR_MULTIPLY));
    EXPECT_EQ(pixel(surface, 210, 100), 0x0000ccU);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);

    // And in an export of the document
    xoj::test::TempDir dir;
    xoj::exporting::PngExportFormat format;
    const PageRangeVector range = {{0, 0}};
    ImageExport image(OutputSource::headless(doc), dir.path() / "page.png", format, EXPORT_BACKGROUND_NONE, range);
    SilentListener listener;
    image.exportGraphics(&listener);
    ASSERT_EQ(image.getLastErrorMsg(), "");
    fs::path written;
    for (const auto& file: fs::directory_iterator(dir.path())) {
        written = file.path();
    }
    cairo_surface_t* exported = cairo_image_surface_create_from_png(written.string().c_str());
    ASSERT_EQ(cairo_surface_status(exported), CAIRO_STATUS_SUCCESS) << written;
    const double scale = cairo_image_surface_get_width(exported) / 300.0;
    EXPECT_EQ(pixel(exported, static_cast<int>(210 * scale), static_cast<int>(100 * scale)), 0x0000ccU);
    cairo_surface_destroy(exported);

    // The step of the insert takes it off the page again
    undoRedo.undo();
    undoRedo.undo();
    EXPECT_EQ(layer->getElements().size(), 1U);
}
