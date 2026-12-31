#include <algorithm>
#include <cstdlib>
#include <vector>

#include <gtest/gtest.h>

#include "model/Point.h"
#include "model/Stroke.h"
#include "util/Range.h"
#include "view/Mask.h"
#include "view/StrokeView.h"
#include "view/View.h"

TEST(Mask, TracksEstimatedMemoryAndReset) {
    const Range extent(10.0, 20.0, 110.0, 220.0);
    xoj::view::Mask mask(1, extent, 2.0, CAIRO_CONTENT_COLOR_ALPHA);

    EXPECT_TRUE(mask.isInitialized());
    EXPECT_EQ(mask.getEstimatedMemoryBytes(), 320000U);

    mask.reset();
    EXPECT_FALSE(mask.isInitialized());
    EXPECT_EQ(mask.getEstimatedMemoryBytes(), 0U);
}

TEST(Mask, AccountsForDpiScalingInMemoryEstimate) {
    xoj::view::Mask mask(2, Range(0.0, 0.0, 100.0, 200.0), 2.0, CAIRO_CONTENT_ALPHA);

    EXPECT_EQ(mask.getEstimatedMemoryBytes(), 320000U);
}

TEST(Mask, FastPreviewFilterAppliesToThePaintedSurfaceAndPreservesTargetState) {
    xoj::view::Mask mask(1, Range(0.0, 0.0, 2.0, 2.0), 1.0, CAIRO_CONTENT_COLOR_ALPHA);
    cairo_set_source_rgb(mask.get(), 1.0, 1.0, 1.0);
    cairo_rectangle(mask.get(), 0.0, 0.0, 1.0, 2.0);
    cairo_fill(mask.get());

    const auto render = [&](cairo_filter_t filter, bool useMask) {
        xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 6, 6), xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        cairo_scale(cr.get(), 3.0, 3.0);
        cairo_set_source_rgb(cr.get(), 0.25, 0.5, 0.75);
        auto* originalSource = cairo_get_source(cr.get());
        if (useMask) {
            mask.paintTo(cr.get(), filter);
            EXPECT_EQ(cairo_get_source(cr.get()), originalSource);
            cairo_matrix_t matrix;
            cairo_get_matrix(cr.get(), &matrix);
            EXPECT_EQ(matrix.xx, 3.0);
            EXPECT_EQ(matrix.yy, 3.0);
        } else {
            cairo_set_source_surface(cr.get(), cairo_get_target(mask.get()), 0.0, 0.0);
            cairo_pattern_set_filter(cairo_get_source(cr.get()), filter);
            cairo_paint(cr.get());
        }
        cairo_surface_flush(surface.get());
        auto* data = cairo_image_surface_get_data(surface.get());
        return std::vector<unsigned char>(data, data + 6 * cairo_image_surface_get_stride(surface.get()));
    };

    EXPECT_EQ(render(CAIRO_FILTER_FAST, true), render(CAIRO_FILTER_FAST, false));
    EXPECT_EQ(render(CAIRO_FILTER_GOOD, true), render(CAIRO_FILTER_GOOD, false));
    EXPECT_NE(render(CAIRO_FILTER_FAST, true), render(CAIRO_FILTER_GOOD, true));
}

TEST(Mask, CreateForTargetUsesFallbackDpiScaleOnRecordingSurface) {
    const cairo_rectangle_t extents{0.0, 0.0, 100.0, 100.0};
    xoj::util::CairoSurfaceSPtr recording(cairo_recording_surface_create(CAIRO_CONTENT_COLOR_ALPHA, &extents),
                                          xoj::util::adopt);
    EXPECT_DOUBLE_EQ(xoj::view::Mask::targetDpiScale(recording.get(), 2), 2.0);

    auto recMask =
            xoj::view::Mask::createForTarget(recording.get(), 2, Range(0.0, 0.0, 50.0, 50.0), 1.0, CAIRO_CONTENT_ALPHA);
    EXPECT_TRUE(recMask.isInitialized());
    EXPECT_DOUBLE_EQ(recMask.getDpiScale(), 2.0);
    EXPECT_EQ(recMask.getEstimatedMemoryBytes(), 10000U);

    xoj::util::CairoSurfaceSPtr img(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 64, 64), xoj::util::adopt);
    cairo_surface_set_device_scale(img.get(), 3.0, 3.0);
    EXPECT_DOUBLE_EQ(xoj::view::Mask::targetDpiScale(img.get(), 1), 3.0);
    auto imgMask =
            xoj::view::Mask::createForTarget(img.get(), 1, Range(0.0, 0.0, 10.0, 10.0), 1.0, CAIRO_CONTENT_ALPHA);
    EXPECT_TRUE(imgMask.isInitialized());
    EXPECT_DOUBLE_EQ(imgMask.getDpiScale(), 3.0);
}

TEST(Mask, StrokeViewContextDpiScaleAppliesToRecordingSurface) {
    Stroke s;
    s.setToolType(StrokeTool::HIGHLIGHTER);
    s.setFill(128);
    s.setWidth(4.0);
    s.addPoint(Point(10, 10));
    s.addPoint(Point(40, 40));

    const cairo_rectangle_t extents{0.0, 0.0, 60.0, 60.0};
    xoj::util::CairoSurfaceSPtr recording(cairo_recording_surface_create(CAIRO_CONTENT_COLOR_ALPHA, &extents),
                                          xoj::util::adopt);
    xoj::util::CairoSPtr cr(cairo_create(recording.get()), xoj::util::adopt);
    xoj::view::StrokeView sv(&s);
    sv.draw(xoj::view::Context::createDefault(cr.get(), CAIRO_OPERATOR_MULTIPLY, 2));
    EXPECT_EQ(cairo_status(cr.get()), CAIRO_STATUS_SUCCESS);
}

namespace {
/// A mask at an odd place with a pattern in it, painted into a recording of a part of it, and that into an image
struct RecordedMask {
    static constexpr int SIZE = 60;
    xoj::view::Mask mask{2, Range(7.3, 11.9, 207.3, 211.9), 1.7, CAIRO_CONTENT_COLOR_ALPHA};
    xoj::util::CairoSurfaceSPtr recording;

    explicit RecordedMask(bool copy) {
        for (int i = 0; i < 40; ++i) {
            cairo_set_source_rgba(mask.get(), i / 40.0, 0.5, 1 - i / 40.0, 0.7);
            cairo_rectangle(mask.get(), 5 * i, 5.3 * i, 9, 11);
            cairo_fill(mask.get());
        }
        const cairo_rectangle_t extents{80, 85, 30, 30};
        recording.reset(cairo_recording_surface_create(CAIRO_CONTENT_COLOR_ALPHA, &extents), xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(recording.get()), xoj::util::adopt);
        copy ? mask.paintCopyTo(cr.get()) : mask.paintTo(cr.get());
    }
    std::vector<unsigned char> replay() const {
        xoj::util::CairoSurfaceSPtr image(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, SIZE, SIZE),
                                          xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(image.get()), xoj::util::adopt);
        cairo_scale(cr.get(), 1.7, 1.7);
        cairo_set_source_surface(cr.get(), recording.get(), -80, -85);
        cairo_paint(cr.get());
        cairo_surface_flush(image.get());
        const auto* data = cairo_image_surface_get_data(image.get());
        return {data, data + SIZE * cairo_image_surface_get_stride(image.get())};
    }
};
}  // namespace

TEST(Mask, ACopyOfThePixelsUnderTheClipLooksLikeTheMask) {
    const auto copied = RecordedMask(true).replay();
    const auto linked = RecordedMask(false).replay();
    ASSERT_EQ(copied.size(), linked.size());
    int worst = 0;
    for (size_t i = 0; i < copied.size(); ++i) {
        worst = std::max(worst, std::abs(int(copied[i]) - int(linked[i])));
    }
    EXPECT_LE(worst, 1);
    EXPECT_GT(*std::max_element(copied.begin(), copied.end()), 0) << "tests nothing";
}

TEST(Mask, ARecordingOfACopyIsNotLinkedToTheMask) {
    RecordedMask recorded(true);
    const auto before = recorded.replay();
    // Without telling cairo: who is linked to the mask reads this
    cairo_surface_t* surface = cairo_get_target(recorded.mask.get());
    auto* data = cairo_image_surface_get_data(surface);
    std::fill_n(data, cairo_image_surface_get_height(surface) * cairo_image_surface_get_stride(surface), 0xff);
    EXPECT_EQ(recorded.replay(), before);
}

/// The mask of the whole stroke would be 100000 pixels wide here, more than cairo can do: nothing would be drawn
TEST(Mask, OfATranslucentStrokeOnlyThePartUnderTheClipIsMade) {
    Stroke stroke;
    stroke.setToolType(StrokeTool::HIGHLIGHTER);
    stroke.setWidth(20);
    stroke.setFill(128);
    stroke.setColor(Color(0xffff0000U));
    stroke.addPoint(Point(0, 100));
    stroke.addPoint(Point(500, 100));
    stroke.addPoint(Point(500, 110));

    constexpr int SIZE = 40;
    xoj::util::CairoSurfaceSPtr image(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, SIZE, SIZE), xoj::util::adopt);
    xoj::util::CairoSPtr cr(cairo_create(image.get()), xoj::util::adopt);
    cairo_scale(cr.get(), 200, 200);
    cairo_translate(cr.get(), -250, -100);
    xoj::view::StrokeView(&stroke).draw(xoj::view::Context::createDefault(cr.get(), CAIRO_OPERATOR_MULTIPLY));
    EXPECT_EQ(cairo_status(cr.get()), CAIRO_STATUS_SUCCESS);
    cairo_surface_flush(image.get());
    const auto* data = cairo_image_surface_get_data(image.get());
    EXPECT_NE(data[SIZE / 2 * cairo_image_surface_get_stride(image.get()) + SIZE / 2 * 4 + 3], 0);
}
