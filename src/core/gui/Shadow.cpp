#include "Shadow.h"

#include <cmath>
#include <cstdint>
#include <cstring>

#include <graphene.h>

#include "ShadowCode.c"

Shadow* Shadow::instance = new Shadow();

using u8ptr = const unsigned char*;

Shadow::Shadow() {
    const int sBrSize = shadowBottomRightSize;
    const int sTlSize = shadowTopLeftSize;

    this->edgeTopLeft = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, sTlSize * 2, sTlSize * 2);
    cairo_t* cr = cairo_create(this->edgeTopLeft);
    drawShadowEdge(cr, 0, 0, sTlSize, sTlSize, reinterpret_cast<u8ptr>(shadowEdge1), 0, 0, 0);
    cairo_destroy(cr);

    this->edgeTopRight = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, sBrSize * 2, sTlSize * 2);
    cr = cairo_create(this->edgeTopRight);
    drawShadowEdge(cr, 0, 0, sBrSize, sTlSize, reinterpret_cast<u8ptr>(shadowEdge2), 0, 0, 0);
    cairo_destroy(cr);

    this->edgeBottomRight = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, sBrSize * 2, sBrSize * 2);
    cr = cairo_create(this->edgeBottomRight);
    drawShadowEdge(cr, 0, 0, sBrSize, sBrSize, reinterpret_cast<u8ptr>(shadowEdge3), 0, 0, 0);
    cairo_destroy(cr);

    this->edgeBottomLeft = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, sTlSize * 2, sBrSize * 2);
    cr = cairo_create(this->edgeBottomLeft);
    drawShadowEdge(cr, 0, 0, sTlSize, sBrSize, reinterpret_cast<u8ptr>(shadowEdge4), 0, 0, 0);
    cairo_destroy(cr);
}

Shadow::~Shadow() {
    cairo_surface_destroy(this->edgeBottomLeft);
    cairo_surface_destroy(this->edgeBottomRight);
    cairo_surface_destroy(this->edgeTopLeft);
    cairo_surface_destroy(this->edgeTopRight);
    this->edgeBottomLeft = nullptr;
    this->edgeBottomRight = nullptr;
    this->edgeTopLeft = nullptr;
    this->edgeTopRight = nullptr;

    if (this->left) {
        cairo_surface_destroy(this->left);
    }
    if (this->top) {
        cairo_surface_destroy(this->top);
    }
    if (this->right) {
        cairo_surface_destroy(this->right);
    }
    if (this->bottom) {
        cairo_surface_destroy(this->bottom);
    }

    this->left = nullptr;
    this->top = nullptr;
    this->right = nullptr;
    this->bottom = nullptr;
}

auto Shadow::getShadowBottomRightSize() -> int { return shadowBottomRightSize; }

auto Shadow::getShadowTopLeftSize() -> int { return shadowTopLeftSize; }

void Shadow::drawShadowEdge(cairo_t* cr, int x, int y, int width, int height, const unsigned char* edge, double r,
                            double g, double b) {
    int w = width * 2;
    int h = height * 2;

    for (int u = 0; u < h; u++) {
        for (int i = 0; i < w; i++) {
            double a = edge[u * w + i] / 255.0;
            cairo_set_source_rgba(cr, r, g, b, a);

            cairo_rectangle(cr, x + i, y + u, 1, 1);
            cairo_fill(cr);
        }
    }
}

void Shadow::paintEdge(cairo_t* cr, cairo_surface_t* image, int x, int y, int width, int height) {
    cairo_set_source_surface(cr, image, x - width, y - height);
    cairo_rectangle(cr, x - width, y - height, width * 2, height * 2);
    cairo_fill(cr);
}

static constexpr int PATTERN_LENGTH = 200;  ///< Why not?

static void setPattern(cairo_t* cr, cairo_surface_t* patt, double offsetX, double offsetY) {
    cairo_pattern_t* p = cairo_pattern_create_for_surface(patt);
    cairo_pattern_set_extend(p, CAIRO_EXTEND_REPEAT);
    cairo_matrix_t m;
    cairo_matrix_init_translate(&m, -offsetX, -offsetY);
    cairo_pattern_set_matrix(p, &m);
    cairo_set_source(cr, p);
    cairo_pattern_destroy(p);
}

void Shadow::drawShadowTop(cairo_t* cr, int x, int y, int width, double r, double g, double b) {

    if (!this->top) {
        this->top = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, PATTERN_LENGTH, shadowTopLeftSize);
        cairo_t* cr2 = cairo_create(this->top);

        double a = NAN;

        // draw shadow on top and left
        for (int i = 0; i < shadowTopLeftSize; i++) {
            a = shadowTopLeft[i] / 255.0;
            cairo_set_source_rgba(cr2, r, g, b, a);

            cairo_rectangle(cr2, 0, i, PATTERN_LENGTH, 1);
            cairo_fill(cr2);
        }

        cairo_destroy(cr2);
    }

    setPattern(cr, this->top, x + shadowTopLeftSize, y - shadowTopLeftSize);
    cairo_rectangle(cr, x + shadowTopLeftSize, y - shadowTopLeftSize, width - 2 * shadowTopLeftSize, shadowTopLeftSize);
    cairo_fill(cr);
}

void Shadow::drawShadowLeft(cairo_t* cr, int x, int y, int height, double r, double g, double b) {
    if (!this->left) {
        this->left = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, shadowTopLeftSize, PATTERN_LENGTH);
        cairo_t* cr2 = cairo_create(this->left);

        double a = NAN;

        // draw shadow on top and left
        for (int i = 0; i < shadowTopLeftSize; i++) {
            a = shadowTopLeft[i] / 255.0;
            cairo_set_source_rgba(cr2, r, g, b, a);

            cairo_rectangle(cr2, i, 0, 1, PATTERN_LENGTH);
            cairo_fill(cr2);
        }

        cairo_destroy(cr2);
    }

    setPattern(cr, this->left, x - shadowTopLeftSize, y + shadowTopLeftSize);
    cairo_rectangle(cr, x - shadowTopLeftSize, y + shadowTopLeftSize, shadowTopLeftSize,
                    height - 2 * shadowTopLeftSize);
    cairo_fill(cr);
}

void Shadow::drawShadowRight(cairo_t* cr, int x, int y, int height, double r, double g, double b) {
    if (!this->right) {
        this->right = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, shadowBottomRightSize, PATTERN_LENGTH);
        cairo_t* cr2 = cairo_create(this->right);

        double a = NAN;

        // draw shadow on top and left
        for (int i = 0; i < shadowBottomRightSize; i++) {
            a = shadowBottomRight[i] / 255.0;
            cairo_set_source_rgba(cr2, r, g, b, a);

            cairo_rectangle(cr2, i, 0, 1, PATTERN_LENGTH);
            cairo_fill(cr2);
        }

        cairo_destroy(cr2);
    }

    setPattern(cr, this->right, x, y + shadowBottomRightSize);
    cairo_rectangle(cr, x, y + shadowBottomRightSize, shadowBottomRightSize, height - 2 * shadowBottomRightSize);
    cairo_fill(cr);
}

void Shadow::drawShadowBottom(cairo_t* cr, int x, int y, int width, double r, double g, double b) {
    if (!this->bottom) {
        this->bottom = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, PATTERN_LENGTH, shadowBottomRightSize);
        cairo_t* cr2 = cairo_create(this->bottom);


        // draw shadow on top and left
        for (int i = 0; i < shadowBottomRightSize; i++) {
            auto a = shadowBottomRight[i] / 255.0;
            cairo_set_source_rgba(cr2, r, g, b, a);

            cairo_rectangle(cr2, 0, i, PATTERN_LENGTH, 1);
            cairo_fill(cr2);
        }

        cairo_destroy(cr2);
    }

    setPattern(cr, this->bottom, x + shadowBottomRightSize, y);
    cairo_rectangle(cr, x + shadowBottomRightSize, y, width - 2 * shadowBottomRightSize, shadowBottomRightSize);
    cairo_fill(cr);
}

void Shadow::drawShadowImpl(cairo_t* cr, int x, int y, int width, int height) {
    const int sBrSize = shadowBottomRightSize;
    const int sTlSize = shadowTopLeftSize;

    drawShadowTop(cr, x, y, width - 3, 0, 0, 0);
    drawShadowLeft(cr, x, y, height - 3, 0, 0, 0);
    drawShadowRight(cr, x + width, y - 4, height + 5, 0, 0, 0);
    drawShadowBottom(cr, x - 4, y + height, width + 5, 0, 0, 0);

    paintEdge(cr, this->edgeTopLeft, x, y, sTlSize, sTlSize);
    paintEdge(cr, this->edgeTopRight, x + width + 1, y, sBrSize, sTlSize);
    paintEdge(cr, this->edgeBottomLeft, x, y + height + 1, sTlSize, sBrSize);
    paintEdge(cr, this->edgeBottomRight, x + width + 1, y + height + 1, sBrSize, sBrSize);
}

void Shadow::drawShadow(cairo_t* cr, int x, int y, int width, int height) {
    Shadow::instance->drawShadowImpl(cr, x, y, width, height);
}

static xoj::util::GObjectSPtr<GdkTexture> textureFromCairoSurface(cairo_surface_t* surf) {
    cairo_surface_flush(surf);
    const int w = cairo_image_surface_get_width(surf);
    const int h = cairo_image_surface_get_height(surf);
    const auto stride = static_cast<gsize>(cairo_image_surface_get_stride(surf));
    const gsize totalBytes = stride * static_cast<gsize>(h);
    auto* copy = static_cast<uint8_t*>(g_malloc(totalBytes));
    std::memcpy(copy, cairo_image_surface_get_data(surf), totalBytes);
    auto* bytes = g_bytes_new_take(copy, totalBytes);
    xoj::util::GObjectSPtr<GdkTexture> tex(gdk_memory_texture_new(w, h, GDK_MEMORY_DEFAULT, bytes, stride),
                                           xoj::util::adopt);
    g_bytes_unref(bytes);
    return tex;
}

static xoj::util::GObjectSPtr<GdkTexture> makeShadowStripTexture(const unsigned char* alphas, int count,
                                                                 bool horizontal) {
    const int w = horizontal ? 1 : count;
    const int h = horizontal ? count : 1;
    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t* cr = cairo_create(surf);
    for (int i = 0; i < count; ++i) {
        cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, alphas[i] / 255.0);
        cairo_rectangle(cr, horizontal ? 0 : i, horizontal ? i : 0, 1, 1);
        cairo_fill(cr);
    }
    cairo_destroy(cr);
    auto tex = textureFromCairoSurface(surf);
    cairo_surface_destroy(surf);
    return tex;
}

void Shadow::ensureTextures() {
    if (this->texEdgeTopLeft) {
        return;
    }
    this->texEdgeTopLeft = textureFromCairoSurface(this->edgeTopLeft);
    this->texEdgeTopRight = textureFromCairoSurface(this->edgeTopRight);
    this->texEdgeBottomLeft = textureFromCairoSurface(this->edgeBottomLeft);
    this->texEdgeBottomRight = textureFromCairoSurface(this->edgeBottomRight);
    this->texTop = makeShadowStripTexture(shadowTopLeft, shadowTopLeftSize, true);
    this->texLeft = makeShadowStripTexture(shadowTopLeft, shadowTopLeftSize, false);
    this->texRight = makeShadowStripTexture(shadowBottomRight, shadowBottomRightSize, false);
    this->texBottom = makeShadowStripTexture(shadowBottomRight, shadowBottomRightSize, true);
}

void Shadow::drawShadowNodesImpl(GtkSnapshot* snapshot, double x, double y, int width, int height) {
    const int sBrSize = shadowBottomRightSize;
    const int sTlSize = shadowTopLeftSize;

    const int topW = width - 3 - 2 * sTlSize;
    const int leftH = height - 3 - 2 * sTlSize;
    const int rightH = height + 5 - 2 * sBrSize;
    const int bottomW = width + 5 - 2 * sBrSize;

    if (topW <= 0 || leftH <= 0 || rightH <= 0 || bottomW <= 0) {
        const auto bounds = GRAPHENE_RECT_INIT(static_cast<float>(x - sTlSize), static_cast<float>(y - sTlSize),
                                               static_cast<float>(width + sTlSize + sBrSize + 2),
                                               static_cast<float>(height + sTlSize + sBrSize + 2));
        auto* cr = gtk_snapshot_append_cairo(snapshot, &bounds);
        cairo_translate(cr, x, y);
        drawShadowImpl(cr, 0, 0, width, height);
        cairo_destroy(cr);
        return;
    }

    ensureTextures();

    const auto appendStrip = [&](GdkTexture* tex, double rx, double ry, int rw, int rh) {
        const auto rect = GRAPHENE_RECT_INIT(static_cast<float>(rx), static_cast<float>(ry), static_cast<float>(rw),
                                             static_cast<float>(rh));
        gtk_snapshot_append_scaled_texture(snapshot, tex, GSK_SCALING_FILTER_LINEAR, &rect);
    };
    const auto appendCorner = [&](GdkTexture* tex, double cx, double cy, int cw, int ch) {
        const auto rect = GRAPHENE_RECT_INIT(static_cast<float>(cx - cw), static_cast<float>(cy - ch),
                                             static_cast<float>(cw * 2), static_cast<float>(ch * 2));
        gtk_snapshot_append_texture(snapshot, tex, &rect);
    };

    appendStrip(this->texTop.get(), x + sTlSize, y - sTlSize, topW, sTlSize);
    appendStrip(this->texLeft.get(), x - sTlSize, y + sTlSize, sTlSize, leftH);
    appendStrip(this->texRight.get(), x + width, y - 4 + sBrSize, sBrSize, rightH);
    appendStrip(this->texBottom.get(), x - 4 + sBrSize, y + height, bottomW, sBrSize);

    appendCorner(this->texEdgeTopLeft.get(), x, y, sTlSize, sTlSize);
    appendCorner(this->texEdgeTopRight.get(), x + width + 1, y, sBrSize, sTlSize);
    appendCorner(this->texEdgeBottomLeft.get(), x, y + height + 1, sTlSize, sBrSize);
    appendCorner(this->texEdgeBottomRight.get(), x + width + 1, y + height + 1, sBrSize, sBrSize);
}

void Shadow::drawShadowNodes(GtkSnapshot* snapshot, double x, double y, int width, int height) {
    Shadow::instance->drawShadowNodesImpl(snapshot, x, y, width, height);
}
