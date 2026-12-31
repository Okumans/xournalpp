/*
 * Xournal++
 *
 * Copies of a formula are drawn by several threads
 *
 * @license GNU GPLv2 or later
 */

#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <cairo-pdf.h>
#include <gtest/gtest.h>

#include "model/TexImage.h"
#include "util/raii/CairoWrappers.h"
#include "view/TexImageView.h"
#include "view/View.h"

namespace {

std::string formulaPdf() {
    std::string out;
    xoj::util::CairoSurfaceSPtr surface(cairo_pdf_surface_create_for_stream(
                                                +[](void* closure, const unsigned char* data, unsigned int length) {
                                                    static_cast<std::string*>(closure)->append(
                                                            reinterpret_cast<const char*>(data), length);
                                                    return CAIRO_STATUS_SUCCESS;
                                                },
                                                &out, 40, 24),
                                        xoj::util::adopt);
    xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
    for (int i = 0; i < 12; ++i) {
        cairo_rectangle(cr.get(), 3 * i, i, 2, 10);
        cairo_fill(cr.get());
    }
    cr.reset();
    cairo_surface_finish(surface.get());
    return out;
}

std::string pixelsOf(const TexImage& formula) {
    xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 40, 24), xoj::util::adopt);
    xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
    xoj::view::TexImageView(&formula).draw(xoj::view::Context::createDefault(cr.get(), CAIRO_OPERATOR_MULTIPLY));
    cairo_surface_flush(surface.get());
    return std::string(reinterpret_cast<const char*>(cairo_image_surface_get_data(surface.get())),
                       static_cast<size_t>(cairo_image_surface_get_stride(surface.get())) * 24);
}

}  // namespace

/// A render job draws the formula on the page while the UI thread draws the copy in a selection
TEST(TexImageView, copiesCanBeDrawnByTwoThreads) {
    TexImage formula;
    ASSERT_TRUE(formula.loadData(formulaPdf()));
    const auto copy = formula.cloneTexImage();
    const std::string expected = pixelsOf(formula);
    ASSERT_NE(expected.find_first_not_of('\0'), std::string::npos) << "nothing was drawn";

    constexpr int TIMES = 2000;
    std::vector<int> wrong(2, 0);
    auto drawOften = [&expected](const TexImage& tex, int& count) {
        for (int i = 0; i < TIMES; ++i) {
            count += pixelsOf(tex) != expected;
        }
    };
    std::thread renderJob(drawOften, std::cref(formula), std::ref(wrong[0]));
    drawOften(*copy, wrong[1]);
    renderJob.join();
    EXPECT_EQ(wrong[0], 0);
    EXPECT_EQ(wrong[1], 0);
}
