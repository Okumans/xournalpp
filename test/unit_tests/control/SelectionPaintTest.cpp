/*
 * Xournal++
 *
 * How the contents of a selection are drawn: as sharp as the page, wherever the gestures have brought them
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <utility>
#include <vector>

#include <cairo.h>
#include <gtest/gtest.h>

#include "control/tools/EditSelectionContents.h"
#include "gui/widgets/TileSnap.h"
#include "model/Layer.h"
#include "model/Shape.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "util/raii/CairoWrappers.h"
#include "view/ElementContainerView.h"
#include "view/View.h"

#include "DocumentEdit.h"

namespace {

constexpr int SIZE = 700;
constexpr double ZOOM = 1.7;

class SelectionPaint: public ::testing::Test {
protected:
    SelectionPaint():
            page(std::make_shared<XojPage>(400.0, 400.0)),
            contents({100, 100, 140, 100}, {110, 110, 120, 80}, page, page->getSelectedLayer(), nullptr),
            now(contents.getFrame()) {
        auto stroke = std::make_unique<Stroke>();
        stroke->setWidth(1.3);
        for (const auto& [x, y]: std::vector<std::pair<double, double>>{{112, 112}, {150, 170}, {200, 130}}) {
            stroke->addPoint(Point(x, y));
        }
        add(std::move(stroke));
    }

    void addShape() { add(Shape::makeClosed(ShapeKind::Rectangle, {{180, 150}, 70, 40, 0.3}, Color(0xff2255U), {})); }

    void add(ElementPtr element) {
        auto selected = contents.getSelectedElements();
        selected.push_back({element.get(), static_cast<Element::Index>(selected.size())});
        page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()), std::move(element));
        contents.setElements(selected);
    }

    template <class Draw>
    static xoj::util::CairoSurfaceSPtr picture(Draw&& draw) {
        xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, SIZE, SIZE),
                                            xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        draw(cr.get());
        cairo_surface_flush(surface.get());
        return surface;
    }

    /// As the page draws the elements when it does not hide them
    xoj::util::CairoSurfaceSPtr elements() const {
        return picture([this](cairo_t* cr) {
            cairo_scale(cr, ZOOM, ZOOM);
            xoj::view::ElementContainerView(&contents).draw(
                    xoj::view::Context::createDefault(cr, CAIRO_OPERATOR_MULTIPLY));
        });
    }
    xoj::util::CairoSurfaceSPtr selection(bool resizing = false) {
        return picture([&](cairo_t* cr) { contents.paint(cr, ZOOM, now, resizing, {}); });
    }

    /// The largest difference of a channel of a pixel
    static int difference(const xoj::util::CairoSurfaceSPtr& a, const xoj::util::CairoSurfaceSPtr& b) {
        const auto* p = cairo_image_surface_get_data(a.get());
        const auto* q = cairo_image_surface_get_data(b.get());
        int largest = 0;
        for (int i = 0; i < SIZE * cairo_image_surface_get_stride(a.get()); ++i) {
            largest = std::max(largest, std::abs(p[i] - q[i]));
        }
        return largest;
    }

    void release(CursorSelectionType type) {
        // The undo step refers to the elements only
        const auto step = contents.release(now, type, page->getSelectedLayer(), page, nullptr);
        EXPECT_NE(step, nullptr);
    }

    PageRef page;
    EditSelectionContents contents;
    SelectionFrame now;
};

}  // namespace

TEST_F(SelectionPaint, afterEachReleaseItLooksLikeThePage) {
    addShape();
    EXPECT_GT(difference(selection(), picture([](cairo_t*) {})), 100) << "something is drawn";
    EXPECT_LE(difference(selection(), elements()), 1) << "nothing done yet";

    now.rotation = 0.4;
    selection();  // The picture made during the gesture is not kept
    release(CURSOR_SELECTION_ROTATE);
    EXPECT_LE(difference(selection(), elements()), 1) << "turned";

    now.bounds.width *= 1.5;
    now.snapped.width *= 1.5;
    selection(true);
    release(CURSOR_SELECTION_RIGHT);
    EXPECT_LE(difference(selection(), elements()), 1) << "resized";

    now.bounds.height *= 1.2;
    now.snapped.height *= 1.2;
    release(CURSOR_SELECTION_BOTTOM);
    EXPECT_LE(difference(selection(), elements()), 1) << "resized again";
}

TEST_F(SelectionPaint, aMoveKeepsThePicture) {
    selection();
    for (const auto type: {CURSOR_SELECTION_MOVE, CURSOR_SELECTION_ROTATE, CURSOR_SELECTION_MOVE}) {
        if (type == CURSOR_SELECTION_ROTATE) {
            now.rotation = -0.6;
        } else {
            // Whole pixels: the picture is shown on them
            for (auto* box: {&now.bounds, &now.snapped}) {
                box->x += 17 / ZOOM;
                box->y -= 5 / ZOOM;
            }
        }
        const auto during = selection();
        release(type);
        if (type == CURSOR_SELECTION_MOVE) {
            EXPECT_LE(difference(during, selection()), 1);
        }
        EXPECT_LE(difference(selection(), elements()), 1);
    }
}

TEST_F(SelectionPaint, aShapeIsShownAsTheReleaseWillLeaveIt) {
    addShape();
    now.rotation = 0.4;
    release(CURSOR_SELECTION_ROTATE);
    now.bounds.width *= 1.7;
    now.snapped.width *= 1.7;
    const auto during = selection(true);
    release(CURSOR_SELECTION_RIGHT);
    EXPECT_LE(difference(during, elements()), 1);
}
