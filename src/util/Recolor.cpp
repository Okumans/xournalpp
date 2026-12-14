#include "util/Recolor.h"

#include <algorithm>
#include <cstdlib>

#include "util/Color.h"
#include "util/raii/CairoWrappers.h"

Recolor::Recolor(const ColorU8& light, const ColorU8& dark): dark(dark), light(light) { recalcDiffAndOff(); }

const ColorU8& Recolor::getDark() const { return dark; }

const ColorU8& Recolor::getLight() const { return light; }

void Recolor::recalcDiffAndOff() {
    difference = ColorU8{
            static_cast<uint8_t>(std::abs(static_cast<int16_t>(dark.red) - static_cast<int16_t>(light.red))),
            static_cast<uint8_t>(std::abs(static_cast<int16_t>(dark.green) - static_cast<int16_t>(light.green))),
            static_cast<uint8_t>(std::abs(static_cast<int16_t>(dark.blue) - static_cast<int16_t>(light.blue)))};

    offset = ColorU8{std::min(dark.red, light.red), std::min(dark.green, light.green), std::min(dark.blue, light.blue)};
    ref = ColorU8{
            static_cast<uint8_t>((light.red < dark.red ? 255 : 0)),
            static_cast<uint8_t>((light.green < dark.green ? 255 : 0)),
            static_cast<uint8_t>((light.blue < dark.blue ? 255 : 0)),
    };
}

ColorU8 Recolor::convertColor(const ColorU8& other) const {
    return ColorU8{
            static_cast<uint8_t>(
                    std::min(255, std::min(255, std::abs(static_cast<int>(ref.red) - static_cast<int>(other.red)) *
                                                        static_cast<int>(difference.red) / 255) +
                                          offset.red)),
            static_cast<uint8_t>(
                    std::min(255, std::min(255, std::abs(static_cast<int>(ref.green) - static_cast<int>(other.green)) *
                                                        static_cast<int>(difference.green) / 255) +
                                          offset.green)),
            static_cast<uint8_t>(
                    std::min(255, std::min(255, std::abs(static_cast<int>(ref.blue) - static_cast<int>(other.blue)) *
                                                        static_cast<int>(difference.blue) / 255) +
                                          offset.blue)),
    };
}

void Recolor::recolorCurrentCairoRegion(cairo_t* cr) const {
    xoj::util::CairoSaveGuard guard(cr);

    // Apply inversion
    if (ref.red != 0 || ref.green != 0 || ref.blue != 0) {
        cairo_set_operator(cr, CAIRO_OPERATOR_DIFFERENCE);
        Util::cairo_set_source_rgbi(cr, ref);
        cairo_paint(cr);
    }

    // Scale the spectrum
    if (difference.red != 255 || difference.green != 255 || difference.blue != 255) {
        cairo_set_operator(cr, CAIRO_OPERATOR_MULTIPLY);
        Util::cairo_set_source_rgbi(cr, difference);
        cairo_paint(cr);
    }

    // Move the spectrum
    if (offset.red != 0 || offset.green != 0 || offset.blue != 0) {
        cairo_set_operator(cr, CAIRO_OPERATOR_ADD);
        Util::cairo_set_source_rgbi(cr, offset);
        cairo_paint(cr);
    }
}

void Recolor::toGrapheneColorMatrix(graphene_matrix_t& matrix, graphene_vec4_t& offsetVec) const {
    const float sr = (static_cast<float>(light.red) - static_cast<float>(dark.red)) / 255.0f;
    const float sg = (static_cast<float>(light.green) - static_cast<float>(dark.green)) / 255.0f;
    const float sb = (static_cast<float>(light.blue) - static_cast<float>(dark.blue)) / 255.0f;
    const float m[16] = {
            sr,  0.f, 0.f, 0.f,  //
            0.f, sg,  0.f, 0.f,  //
            0.f, 0.f, sb,  0.f,  //
            0.f, 0.f, 0.f, 1.f,  //
    };
    graphene_matrix_init_from_float(&matrix, m);
    graphene_vec4_init(&offsetVec, static_cast<float>(dark.red) / 255.0f, static_cast<float>(dark.green) / 255.0f,
                       static_cast<float>(dark.blue) / 255.0f, 0.f);
}
