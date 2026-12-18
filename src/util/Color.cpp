#include "util/Color.h"

#include <algorithm>  // for max, min, clamp

float Util::as_grayscale_color(Color color) {
    GdkRGBA components = rgb_to_GdkRGBA(color);
    float componentAvg = static_cast<float>(components.red + components.green + components.blue) / 3.0f;

    return componentAvg;
}

float Util::get_color_contrast(Color color1, Color color2) {
    float grayscale1 = as_grayscale_color(color1);
    float grayscale2 = as_grayscale_color(color2);

    return std::max(grayscale1, grayscale2) - std::min(grayscale1, grayscale2);
}

auto Util::shade(Color color, int percent) -> Color {
    const double t = std::clamp(percent, -100, 100) / 100.0;
    const double target = t < 0 ? 0.0 : 255.0;
    const double a = t < 0 ? -t : t;
    auto mix = [&](uint8_t c) { return static_cast<uint8_t>(c + (target - c) * a + 0.5); };
    Color out = color;
    out.red = mix(color.red);
    out.green = mix(color.green);
    out.blue = mix(color.blue);
    return out;
}

auto Util::rgb_to_hex_string(Color rgb) -> std::string {
    static constexpr char HEX[] = "0123456789abcdef";
    return std::string{
            '#',
            HEX[(rgb.red >> 4U) & 0xFU],
            HEX[rgb.red & 0xFU],
            HEX[(rgb.green >> 4U) & 0xFU],
            HEX[rgb.green & 0xFU],
            HEX[(rgb.blue >> 4U) & 0xFU],
            HEX[rgb.blue & 0xFU],
    };
}
