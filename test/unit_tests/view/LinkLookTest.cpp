/*
 * Xournal++
 *
 * What links look like on the canvas, and that they look like anything else elsewhere
 *
 * @license GNU GPLv2 or later
 */

#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <cairo.h>
#include <gtest/gtest.h>

#include "control/interaction/ElementInteraction.h"
#include "control/interaction/PageLinks.h"
#include "model/Element.h"
#include "model/Image.h"
#include "model/Layer.h"
#include "model/Link.h"
#include "model/LinkTarget.h"
#include "model/Shape.h"
#include "model/Stroke.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "util/raii/CairoWrappers.h"
#include "view/DocumentView.h"
#include "view/HiddenElements.h"
#include "view/LinkLook.h"

#include "DocumentEdit.h"

using namespace xoj::view;

namespace {
constexpr int SIZE = 200;

class Picture {
public:
    Picture(): surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, SIZE, SIZE), xoj::util::adopt) {}
    xoj::util::CairoSPtr context() { return xoj::util::CairoSPtr(cairo_create(surface.get()), xoj::util::adopt); }
    uint32_t at(int x, int y) const {
        cairo_surface_flush(surface.get());
        uint32_t p = 0;
        std::memcpy(
                &p,
                cairo_image_surface_get_data(surface.get()) + y * cairo_image_surface_get_stride(surface.get()) + x * 4,
                4);
        return p;
    }
    int alphaAt(int x, int y) const { return static_cast<int>(at(x, y) >> 24U); }
    bool operator==(const Picture& o) const {
        for (int y = 0; y < SIZE; ++y) {
            for (int x = 0; x < SIZE; ++x) {
                if (at(x, y) != o.at(x, y)) {
                    return false;
                }
            }
        }
        return true;
    }

private:
    xoj::util::CairoSurfaceSPtr surface;
};

Picture paint(const LinkLook& look, LinkState state, double zoom = 1) {
    Picture p;
    auto cr = p.context();
    cairo_scale(cr.get(), zoom, zoom);
    look.paint(cr.get(), zoom, Color(0x0066ffU), state);
    return p;
}

Picture drawPage(const PageRef& page, const LinkMarks* marks) {
    Picture p;
    DocumentView view;
    view.setLinkMarks(marks);
    view.drawPage(page, p.context().get(), true, xoj::view::BACKGROUND_WITHOUT_PDF);
    return p;
}

std::vector<std::unique_ptr<Element>> oneOfEachKind() {
    std::vector<std::unique_ptr<Element>> all;
    auto stroke = std::make_unique<Stroke>();
    stroke->setWidth(3);
    stroke->addPoint(Point(40, 50));
    stroke->addPoint(Point(140, 50));
    all.push_back(std::move(stroke));
    all.push_back(Shape::makeClosed(ShapeKind::Ellipse, {{90, 90}, 60, 40, 0}, Color(0xffff0000U), {}));
    all.push_back(Shape::makeLinear(ShapeKind::Arrow, {{40, 40}, {140, 140}}, Color(0xffff0000U), {}));
    auto text = std::make_unique<Text>();
    text->setText("two\nlines");
    text->setFont(XojFont("Sans", 12));
    text->move(40, 40);
    all.push_back(std::move(text));
    auto link = std::make_unique<Link>();
    link->setText("link");
    link->move(40, 40);
    all.push_back(std::move(link));
    all.push_back(std::make_unique<Image>());
    all.push_back(std::make_unique<TexImage>());
    return all;
}
}  // namespace

TEST(LinkLook, everyKindOfElementHasOneAndStaysInItsBounds) {
    for (const auto& e: oneOfEachKind()) {
        const auto& interaction = xoj::interaction::interactionFor(*e);
        const auto look = interaction.linkLook(*e);
        ASSERT_NE(look, nullptr) << e->getType();
        EXPECT_TRUE(look->equals(*interaction.linkLook(*e))) << e->getType();
        for (double zoom: {0.5, 1.0}) {
            const Range b = look->bounds(zoom);
            for (LinkState state: {LinkState::Rest, LinkState::Hovered}) {
                const Picture p = paint(*look, state, zoom);
                for (int y = 0; y < SIZE; ++y) {
                    for (int x = 0; x < SIZE; ++x) {
                        if (p.alphaAt(x, y) != 0) {
                            ASSERT_GE(x + 1, b.minX * zoom) << e->getType();
                            ASSERT_LE(x, b.maxX * zoom) << e->getType();
                            ASSERT_GE(y + 1, b.minY * zoom) << e->getType();
                            ASSERT_LE(y, b.maxY * zoom) << e->getType();
                        }
                    }
                }
            }
        }
    }
}

TEST(LinkLook, outlineIsFaintAtRestAndClearUnderThePointer) {
    const OutlineLook look({{{{40, 100}, {160, 100}}, false}}, 4);
    const int rest = paint(look, LinkState::Rest).alphaAt(100, 100);
    const int hovered = paint(look, LinkState::Hovered).alphaAt(100, 100);
    EXPECT_GT(rest, 0);
    EXPECT_GT(hovered, rest);
    EXPECT_EQ(paint(look, LinkState::Hovered).alphaAt(100, 60), 0) << "it follows the line";
}

TEST(LinkLook, underline) {
    const UnderlineLook look({UnderlineLook::line({40, 40, 100, 20})});
    const Picture rest = paint(look, LinkState::Rest);
    const Picture hovered = paint(look, LinkState::Hovered);
    EXPECT_EQ(rest.alphaAt(90, 50), 0) << "no tint at rest";
    EXPECT_GT(hovered.alphaAt(90, 50), 0);
    int line = 0;
    for (int y = 55; y < 66; ++y) {
        line = std::max(line, rest.alphaAt(90, y));
    }
    EXPECT_GT(line, 0);

    const UnderlineLook underlinedAnyway({UnderlineLook::line({40, 40, 100, 20})}, false);
    EXPECT_TRUE(paint(underlinedAnyway, LinkState::Rest) == Picture());
}

TEST(LinkLook, marksAreForTheCanvasOnly) {
    const LinkMarks marks{&xoj::interaction::linkLooksOf, Color(0x0066ffU), 1};
    const auto plain = std::make_shared<XojPage>(SIZE, SIZE);
    const auto linked = std::make_shared<XojPage>(SIZE, SIZE);
    for (auto& e: oneOfEachKind()) {
        if (e->getType() == ELEMENT_IMAGE || e->getType() == ELEMENT_TEXIMAGE) {
            continue;  // these have no picture
        }
        auto copy = e->clone();
        copy->setLink(std::make_shared<UrlTarget>("https://example.org"));
        linked->getSelectedLayer()->addElement(xoj::test::writeTo(*linked->getSelectedLayer()), std::move(copy));
        plain->getSelectedLayer()->addElement(xoj::test::writeTo(*plain->getSelectedLayer()), std::move(e));
    }
    EXPECT_TRUE(drawPage(plain, nullptr) == drawPage(linked, nullptr)) << "print, export and thumbnails show no marks";
    EXPECT_TRUE(drawPage(plain, nullptr) == drawPage(plain, &marks)) << "a page without links looks the same";
    EXPECT_FALSE(drawPage(linked, nullptr) == drawPage(linked, &marks));
}

// Any kind of element, not only the text the editor hides
TEST(LinkLook, aHiddenElementHasNeitherPictureNorMark) {
    const LinkMarks marks{&xoj::interaction::linkLooksOf, Color(0x0066ffU), 1};
    const auto empty = std::make_shared<XojPage>(SIZE, SIZE);
    for (auto& e: oneOfEachKind()) {
        if (e->getType() == ELEMENT_IMAGE || e->getType() == ELEMENT_TEXIMAGE) {
            continue;  // these have no picture
        }
        SCOPED_TRACE(e->getType());
        e->setLink(std::make_shared<UrlTarget>("https://example.org"));
        const auto page = std::make_shared<XojPage>(SIZE, SIZE);
        const xoj::view::HiddenElements hidden({e.get()}, {});
        page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()), std::move(e));

        Picture p;
        DocumentView view;
        view.setLinkMarks(&marks);
        view.setHidden(&hidden);
        view.drawPage(page, p.context().get(), true, xoj::view::BACKGROUND_WITHOUT_PDF);
        EXPECT_TRUE(p == drawPage(empty, nullptr));
    }
}
