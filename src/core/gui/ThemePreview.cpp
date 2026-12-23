#include "ThemePreview.h"

#include <algorithm>  // for max
#include <array>
#include <cstddef>    // for size_t
#include <exception>  // for exception
#include <memory>     // for unique_ptr
#include <utility>    // for move, pair

#include <glib.h>

#include "control/tools/SelectionHandles.h"  // for Metrics
#include "gui/PageFrame.h"
#include "gui/toolbarMenubar/model/ColorPalette.h"
#include "util/raii/CairoWrappers.h"  // for CairoSaveGuard
#include "util/safe_casts.h"          // for round_cast

namespace xoj::theme {
namespace {
using Rect = ThemePreview::Geometry::Rect;

/// Libadwaita's window colors. It only tells those of the style in use, but a preset may ask for the other one.
struct ChromeColors {
    Color background;
    Color foreground;
};
constexpr ChromeColors LIGHT_CHROME{Color(0xfffafafbU), Color(0xff000006U)};
constexpr ChromeColors DARK_CHROME{Color(0xff222226U), Colors::white};

/// How the preview shows a canvas role
enum class Sample {
    Elsewhere,       ///< Not a filled area, or nothing one sees while looking at a page
    TextBackground,  ///< Filled, under the text
    Overlay,         ///< Filled and outlined, over the ink
};
struct RoleSample {
    CanvasRole role;
    Sample sample;
    Rect ThemePreview::Geometry::* area;
};

/// One row per role: a new role does not compile before it is decided here how to show it
constexpr auto ROLE_SAMPLES = std::to_array<RoleSample>({
        {CanvasRole::PageBorder, Sample::Elsewhere, nullptr},  // the PageFrame
        {CanvasRole::Selection, Sample::Overlay, &ThemePreview::Geometry::selection},
        {CanvasRole::SearchHit, Sample::Overlay, &ThemePreview::Geometry::searchHit},
        {CanvasRole::SearchHitActive, Sample::Overlay, &ThemePreview::Geometry::searchHitActive},
        {CanvasRole::LinkHighlight, Sample::Elsewhere, nullptr},  // only under the pointer
        {CanvasRole::TextSelection, Sample::TextBackground, &ThemePreview::Geometry::textSelection},
        {CanvasRole::SelectionAction, Sample::Elsewhere, nullptr},  // not drawn by the application
        {CanvasRole::BindTarget, Sample::Elsewhere, nullptr},       // only while an arrow is dragged
});
constexpr auto everyRoleHasASample() -> bool {
    if (ROLE_SAMPLES.size() != CANVAS_ROLE_COUNT) {
        return false;
    }
    for (size_t i = 0; i < ROLE_SAMPLES.size(); ++i) {
        if (indexOf(ROLE_SAMPLES[i].role) != i) {
            return false;
        }
    }
    return true;
}
static_assert(everyRoleHasASample(), "ROLE_SAMPLES needs one row per CanvasRole, in their order");

/// The smallest picture there is room for everything in. Smaller ones are scaled down as a whole.
constexpr double MIN_WIDTH = 132;
constexpr int CHROME_HEIGHT = 14;
constexpr int PAGE_MARGIN = 12;  ///< From the page to the edges of the picture
constexpr int PAGE_GAP = 16;     ///< Between the pages
constexpr int PAGE_PADDING = 8;  ///< From the edges of the page to what is on it
constexpr int LINE_HEIGHT = 10;  ///< From one line of text to the next
constexpr double PEN_WIDTH = 1.75;
constexpr double TEXT_WIDTH = 2.5;
constexpr size_t WAVE_COUNT = 5;

auto loadInks(const ThemePreset& preset) -> std::vector<Color> {
    Palette palette(ThemePresets::resolvePalettePath(preset));
    try {
        palette.load();
    } catch (const std::exception& e) {
        g_debug("Theme preview: showing the default palette: %s", e.what());
        palette = Palette(fs::path());
        palette.load_default();
    }
    std::vector<Color> inks;
    inks.reserve(palette.size());
    for (size_t i = 0; i < palette.size(); ++i) {
        inks.push_back(palette.getColorAt(i).getColor());
    }
    return inks;
}

void addRect(cairo_t* cr, const Rect& r) { cairo_rectangle(cr, r.x, r.y, r.width, r.height); }

/// Handwriting: `count` arches between (x, y) and (x + width, y)
void addWave(cairo_t* cr, double x, double y, double width, double height, int count) {
    const double step = width / (2 * count);
    cairo_move_to(cr, x, y);
    for (int i = 0; i < 2 * count; ++i) {
        const double peak = y + (i % 2 == 0 ? -height : height);
        const double from = x + i * step;
        cairo_curve_to(cr, from + step * 0.35, peak, from + step * 0.65, peak, from + step, y);
    }
}

/// The baseline-free middle of a line of text
auto middle(const Rect& r) -> double { return r.y + r.height / 2.0; }
}  // namespace

ThemePreview::ThemePreview(ThemePreset p, std::optional<Color> accent, bool pageShadow):
        preset(std::move(p)), accent(accent), pageShadow(pageShadow), inks(loadInks(preset)) {}

auto ThemePreview::geometry(int width, int height) -> Geometry {
    Geometry g{};
    g.chrome = {0, 0, width, CHROME_HEIGHT};

    const int top = CHROME_HEIGHT + PAGE_MARGIN;
    g.page = {PAGE_MARGIN, top, std::max(1, round_cast<int>(width * 0.66)), std::max(1, height - top - PAGE_MARGIN)};
    g.nextPage = g.page;
    g.nextPage.x += g.page.width + PAGE_GAP;

    // Two lines of text on the left, something selected on the right
    const int left = g.page.x + PAGE_PADDING;
    const double textWidth = g.page.width * 0.5;
    const int firstLine = g.page.y + round_cast<int>(g.page.height * 0.32);
    auto inLine = [&](int line, double from, double to) {
        return Rect{left + round_cast<int>(textWidth * from), firstLine + line * LINE_HEIGHT,
                    round_cast<int>(textWidth * (to - from)), LINE_HEIGHT - 2};
    };
    g.textSelection = inLine(0, 0.25, 0.8);
    g.searchHit = inLine(1, 0, 0.35);
    g.searchHitActive = inLine(1, 0.5, 0.85);

    const int side = round_cast<int>(g.page.width * 0.25);
    g.selection = {g.page.x + g.page.width - PAGE_PADDING - side, g.page.y + PAGE_PADDING, side,
                   round_cast<int>(g.page.height * 0.45)};
    return g;
}

auto ThemePreview::color(Color ThemePreset::* member) const -> Color {
    for (const auto& field: ThemePresets::COLOR_FIELDS) {
        if (!field.role && field.member == member) {
            return ThemePresets::resolveColor(field, this->preset, this->accent);
        }
    }
    return this->preset.*member;
}

auto ThemePreview::role(CanvasRole role) const -> Color {
    return ThemePresets::resolveRole(this->preset, role, this->accent);
}

auto ThemePreview::ink(size_t n) const -> Color { return this->inks[n % this->inks.size()]; }

void ThemePreview::draw(cairo_t* cr, int width, int height, double scale) const {
    xoj::util::CairoSaveGuard guard(cr);
    if (const double shrink = width / MIN_WIDTH; shrink < 1) {
        cairo_scale(cr, shrink, shrink);
        width = round_cast<int>(MIN_WIDTH);
        height = round_cast<int>(height / shrink);
        scale *= shrink;
    }
    const Geometry g = geometry(width, height);

    Util::cairo_set_source_rgbi(cr, color(&ThemePreset::betweenPagesColor));
    cairo_rectangle(cr, 0, 0, width, height);
    cairo_fill_preserve(cr);
    cairo_clip(cr);

    for (const auto& [page, frame]: {std::pair{&g.nextPage, std::optional<Color>()},
                                     std::pair{&g.page, std::optional(role(CanvasRole::PageBorder))}}) {
        PageFrame{frame, this->pageShadow, scale}.draw(cr, page->x, page->y, page->width, page->height);
        Util::cairo_set_source_rgbi(cr, color(&ThemePreset::pageColor));
        addRect(cr, *page);
        cairo_fill(cr);
    }

    for (const auto& s: ROLE_SAMPLES) {
        if (s.sample == Sample::TextBackground) {
            Util::cairo_set_source_rgbi(cr, role(s.role), CanvasColors::fillAlpha(s.role));
            addRect(cr, g.*s.area);
            cairo_fill(cr);
        }
    }
    drawTextLines(cr, g);
    drawHandwriting(cr, g);
    for (const auto& s: ROLE_SAMPLES) {
        if (s.sample == Sample::Overlay) {
            const Rect& r = g.*s.area;
            Util::cairo_set_source_rgbi(cr, role(s.role), CanvasColors::fillAlpha(s.role));
            addRect(cr, r);
            cairo_fill(cr);
            Util::cairo_set_source_rgbi(cr, role(s.role));
            cairo_set_line_width(cr, SelectionHandles::Metrics::BOX_STROKE);
            cairo_rectangle(cr, r.x + 0.5, r.y + 0.5, r.width - 1, r.height - 1);
            cairo_stroke(cr);
        }
    }

    drawChrome(cr, g.chrome);
}

void ThemePreview::drawChrome(cairo_t* cr, const Geometry::Rect& area) const {
    auto drawPart = [&](const ChromeColors& colors, double from, double to) {
        xoj::util::CairoSaveGuard guard(cr);
        cairo_rectangle(cr, area.x + from * area.width, area.y, (to - from) * area.width, area.height);
        cairo_clip(cr);
        Util::cairo_set_source_rgbi(cr, colors.background);
        cairo_paint(cr);
        // Some tools at the start, the menu at the end
        Util::cairo_set_source_rgbi(cr, colors.foreground, 0.6);
        for (const double x: {8.0, 17.0, 26.0, area.width - 8.0}) {
            cairo_rectangle(cr, area.x + x - 2, area.y + area.height / 2.0 - 2, 4, 4);
        }
        cairo_fill(cr);
    };
    if (this->preset.variant == THEME_VARIANT_FORCE_LIGHT) {
        drawPart(LIGHT_CHROME, 0, 1);
    } else if (this->preset.variant == THEME_VARIANT_FORCE_DARK) {
        drawPart(DARK_CHROME, 0, 1);
    } else {
        // Whatever the system says: may be either
        drawPart(LIGHT_CHROME, 0, 0.5);
        drawPart(DARK_CHROME, 0.5, 1);
    }
}

void ThemePreview::drawTextLines(cairo_t* cr, const Geometry& g) const {
    const double left = g.page.x + PAGE_PADDING;
    const double right = left + g.page.width * 0.5;
    Util::cairo_set_source_rgbi(cr, ink(0));
    cairo_set_line_width(cr, TEXT_WIDTH);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
    // Words
    const std::array<double, 4> dashes = {9, 3, 14, 3};
    cairo_set_dash(cr, dashes.data(), static_cast<int>(dashes.size()), 0);
    for (const double y: {middle(g.textSelection), middle(g.searchHit)}) {
        cairo_move_to(cr, left, y);
        cairo_line_to(cr, right, y);
        cairo_stroke(cr);
    }
    cairo_set_dash(cr, nullptr, 0, 0);
}

void ThemePreview::drawHandwriting(cairo_t* cr, const Geometry& g) const {
    cairo_set_line_width(cr, PEN_WIDTH);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    size_t next = 0;

    // The title
    const double left = g.page.x + PAGE_PADDING;
    Util::cairo_set_source_rgbi(cr, ink(next++));
    addWave(cr, left, g.page.y + g.page.height * 0.17, g.page.width * 0.36, 3, 4);
    cairo_stroke(cr);

    // What is selected
    Util::cairo_set_source_rgbi(cr, ink(next++));
    const double inset = 5;
    addWave(cr, g.selection.x + inset, middle(g.selection), g.selection.width - 2 * inset, g.selection.height * 0.4, 1);
    cairo_stroke(cr);

    // More of the inks
    const double pitch = (g.page.width - 2.0 * PAGE_PADDING) / static_cast<double>(WAVE_COUNT);
    for (size_t i = 0; i < WAVE_COUNT; ++i) {
        Util::cairo_set_source_rgbi(cr, ink(next++));
        addWave(cr, left + static_cast<double>(i) * pitch, g.page.y + g.page.height * 0.83, pitch * 0.75, 3, 2);
        cairo_stroke(cr);
    }
}

void ThemePreview::showIn(GtkDrawingArea* area) const {
    // Setting the function also redraws
    gtk_drawing_area_set_draw_func(
            area,
            +[](GtkDrawingArea* area, cairo_t* cr, int width, int height, gpointer d) {
                static_cast<const ThemePreview*>(d)->draw(cr, width, height,
                                                          gtk_widget_get_scale_factor(GTK_WIDGET(area)));
            },
            std::make_unique<ThemePreview>(*this).release(), +[](gpointer d) { delete static_cast<ThemePreview*>(d); });
}

}  // namespace xoj::theme
