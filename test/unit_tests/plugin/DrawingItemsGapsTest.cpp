/*
 * Tests from the review of the drawing items (D-1): each fails for a fault which the tests of the branch let through
 */
#include <cmath>
#include <memory>
#include <string>

#include <cairo-svg.h>
#include <gtest/gtest.h>

#include "config-features.h"  // for ENABLE_PLUGINS
#ifdef ENABLE_PLUGINS
#include "model/Drawing.h"
#include "plugin/PreviewItems.h"
#include "util/raii/CairoWrappers.h"
#include "view/DrawingView.h"
#include "view/View.h"
extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}
namespace {
std::shared_ptr<const Drawing> read(const std::string& chunk) {
    std::unique_ptr<lua_State, decltype(&lua_close)> L(luaL_newstate(), lua_close);
    luaL_openlibs(L.get());
    if (luaL_dostring(L.get(), chunk.c_str()) != LUA_OK) {
        ADD_FAILURE() << lua_tostring(L.get(), -1);
        return nullptr;
    }
    return xoj::plugin::readPreview(L.get(), 1, {}).value();
}
void paint(cairo_surface_t* s, const Drawing& d) {
    xoj::util::CairoSPtr cr(cairo_create(s), xoj::util::adopt);
    xoj::view::drawDrawing(d, xoj::view::Context::createDefault(cr.get(), CAIRO_OPERATOR_MULTIPLY, 1));
    cairo_surface_flush(s);
}
struct Picture {
    xoj::util::CairoSurfaceSPtr s{cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 200, 200), xoj::util::adopt};
    explicit Picture(const Drawing& d) { paint(s.get(), d); }
    unsigned alpha(int x, int y) const {
        const auto* row = cairo_image_surface_get_data(s.get()) + y * cairo_image_surface_get_stride(s.get());
        return reinterpret_cast<const uint32_t*>(row)[x] >> 24;
    }
};
}  // namespace

TEST(DrawingItemsGaps, theClipOfAnOuterGroupStaysWhereItIs) {  // fault 3
    const Picture p(*read("return {{kind='group', clip={x=0,y=0,width=10,height=10}, {kind='group', x=50, y=50,"
                          "{kind='path', points={0,0,20,0,20,20,0,20}, fill=0}}}}"));
    EXPECT_EQ(p.alpha(55, 55), 0U);
}
TEST(DrawingItemsGaps, aTranslucentLongLineIsNotDarkerWherePiecesMeet) {  // fault 4
    const Picture p(*read("local l = {} for i = 0, 400 do l[2*i+1] = i % 2 == 0 and 20 or 180 l[2*i+2] = 100 end "
                          "return {{kind='path', points=l, color=0, opacity=0.5, lineWidth=10}}"));
    EXPECT_NEAR(p.alpha(100, 100), 128, 2);
}
TEST(DrawingItemsGaps, aVectorTargetKeepsEveryPoint) {  // fault 5
    std::string out;
    {
        xoj::util::CairoSurfaceSPtr s(cairo_svg_surface_create_for_stream(
                                              [](void* to, const unsigned char* d, unsigned n) {
                                                  static_cast<std::string*>(to)->append(
                                                          reinterpret_cast<const char*>(d), n);
                                                  return CAIRO_STATUS_SUCCESS;
                                              },
                                              &out, 200, 200),
                                      xoj::util::adopt);
        paint(s.get(), *read("local l = {} for i = 1, 3000 do l[2*i-1] = i / 15 l[2*i] = i % 2 == 0 and 20 + i % 7 or "
                             "180 - i % 5 end "
                             "return {{kind='path', points=l, color=0}}"));
        cairo_surface_finish(s.get());
    }
    size_t lines = 0;
    for (size_t at = out.find(" L "); at != std::string::npos; at = out.find(" L ", at + 1)) {
        ++lines;
    }
    EXPECT_GE(lines, 2500U);  // Cairo itself leaves out what lies on one straight line
}
TEST(DrawingItemsGaps, theBoundsOfATurnedGroup) {  // fault 7
    const Range b = read("return {{kind='group', angle=45, {kind='path', points={0,0,100,0,100,100,0,100}, fill=0}}}")
                            ->bounds();
    EXPECT_NEAR(b.maxY, 100 * std::sqrt(2), 0.01);
    EXPECT_NEAR(b.minX, -50 * std::sqrt(2), 0.01);
}
TEST(DrawingItemsGaps, anAnchorInTheMiddleAlignsTheLines) {  // fault 8
    const Picture p(*read("return {{kind='text', text='WWWWWWWW\\nW', x=100, y=10, anchor='top',"
                          "font={name='Sans', size=14}}}"));
    int left = 200;
    int right = 0;
    for (int y = 32; y < 60; ++y) {
        for (int x = 0; x < left; ++x) {
            if (p.alpha(x, y) > 100) {
                left = x;
            }
        }
        for (int x = 199; x > right; --x) {
            if (p.alpha(x, y) > 100) {
                right = x;
            }
        }
    }
    EXPECT_NEAR((left + right) / 2.0, 100, 3) << "the short second line is in the middle too";
}
TEST(DrawingItemsGaps, theLineAroundAGradientIsWithinTheBounds) {  // fault 9
    const Range b = read("return {{kind='path', points={50,50,100,50,100,100}, color=0, lineWidth=40, fill={from={x=0,"
                         "y=0}, to={x=9,y=9}, stops={{color=0},{color=1}}}}}")
                            ->bounds();
    EXPECT_NEAR(b.minX, 30, 0.01);
    EXPECT_NEAR(b.maxY, 120, 0.01);
}
TEST(DrawingItemsGaps, anArcIsRound) {  // fault 11
    const auto d = read("return {{kind='path', steps={{'arc', 0, 0, 100, 10, 340}}, color=0}}");
    const auto& path = d->items()[0].path;
    for (size_t i = 1; i < path.size(); ++i) {
        const auto& a = path[i - 1].to;
        const auto& s = path[i];
        EXPECT_NEAR(
                std::hypot((a.x + 3 * s.c1.x + 3 * s.c2.x + s.to.x) / 8, (a.y + 3 * s.c1.y + 3 * s.c2.y + s.to.y) / 8),
                100, 0.001);
    }
}
TEST(DrawingItemsGaps, fillOpacityCountsForAGradient) {  // fault 12
    const auto d = read("return {{kind='path', points={0,0,1,1}, opacity=0.5, fillOpacity=0.5, fill={from={x=0,y=0},"
                        "to={x=9,y=9}, stops={{color=0},{color=1}}}}}");
    EXPECT_EQ(d->items()[0].gradient->stops[0].color.alpha, 64);
}
#endif
