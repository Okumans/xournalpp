/*
 * Xournal++
 *
 * Canvas color roles: the colors the canvas draws its interaction overlays with (selection, search hits, links, ...).
 * One table describes every role; Settings storage, theme presets (file format, apply, dialog) and the renderers are
 * all driven by it. Adding a role = one CanvasRole value + one row of CANVAS_ROLES (+ a preset value in
 * ThemePresets::builtinPresets).
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>
#include <cstddef>  // for size_t
#include <optional>
#include <string_view>

#include "util/Color.h"

/// How a color follows the system accent color
struct AccentRule {
    /// Use the system accent color when the platform exposes one (else the fixed color)
    bool use = false;
    /// Tone of the accent, -100..100 (see Util::shade): -20 = 20% darker, 30 = 30% lighter
    int shade = 0;

    bool operator==(const AccentRule&) const = default;
};

/// What the canvas colors are for. The order is the order in CANVAS_ROLES.
enum class CanvasRole : size_t {
    PageBorder,       ///< Frame of the current page
    Selection,        ///< Lasso, rubber band, selection box and its handles, image/PDF selection, vertical space aid
    SearchHit,        ///< Search results
    SearchHitActive,  ///< The search result in focus
    LinkHighlight,    ///< Hovered or edited link
    TextSelection,    ///< Selected text of the text tool
    SelectionAction,  ///< Destructive actions on the selection (none is drawn today; kept for saved settings)
    BindTarget,       ///< Highlight on a closed shape while an arrow or line end snaps to it
};

/// Defaults shared by the Settings and the built-in Light preset
namespace CanvasColors {
/// Between the pages: libadwaita's light sidebar shade
inline constexpr Color BACKGROUND{0xffebebedU};
/// Frame of the current page: libadwaita's blue
inline constexpr Color PAGE_BORDER{0xff3584e4U};
}  // namespace CanvasColors

struct CanvasRoleSpec {
    CanvasRole role;
    /// Key in the preset file (the accent keys are <key>Accent and <key>AccentShade)
    std::string_view key;
    /// Property in settings.xml
    std::string_view settingsKey;
    /// Color without accent support (and the default of the setting)
    Color fallback;
    /// Opacity of the filling the renderers use with this role (1: no translucent filling)
    double fillAlpha;
    /// Color button of the settings dialog; nullptr: no widget (the preset value is carried along unchanged)
    const char* widgetId;
};

constexpr size_t CANVAS_ROLE_COUNT = 8;

constexpr std::array<CanvasRoleSpec, CANVAS_ROLE_COUNT> CANVAS_ROLES = {{
        {CanvasRole::PageBorder, "pageBorder", "selectionBorderColor", CanvasColors::PAGE_BORDER, 1.0, "colorBorder"},
        {CanvasRole::Selection, "selectionMarker", "selectionMarkerColor", Colors::xopp_cornflowerblue, 0.3,
         "colorSelection"},
        {CanvasRole::SearchHit, "searchHit", "searchHitColor", Colors::xopp_cornflowerblue, 0.3, nullptr},
        {CanvasRole::SearchHitActive, "searchHitActive", "activeSelectionColor", Colors::lawngreen, 0.3,
         "colorSelectionActive"},
        {CanvasRole::LinkHighlight, "linkHighlight", "linkHighlightColor", Colors::xopp_cornflowerblue, 0.14, nullptr},
        {CanvasRole::TextSelection, "textSelection", "textSelectionColor", Colors::xopp_cornflowerblue, 1.0, nullptr},
        {CanvasRole::SelectionAction, "selectionAction", "selectionActionColor", Color(0xffc01c28U), 1.0, nullptr},
        {CanvasRole::BindTarget, "bindTarget", "bindTargetColor", Colors::xopp_cornflowerblue, 0.5, nullptr},
}};

constexpr auto indexOf(CanvasRole role) -> size_t { return static_cast<size_t>(role); }

/// specOf() indexes the table by role: the rows must stay in CanvasRole order
constexpr auto rolesInEnumOrder() -> bool {
    for (size_t i = 0; i < CANVAS_ROLES.size(); ++i) {
        if (indexOf(CANVAS_ROLES[i].role) != i) {
            return false;
        }
    }
    return true;
}
static_assert(rolesInEnumOrder(), "CANVAS_ROLES rows must follow the CanvasRole order");
constexpr auto specOf(CanvasRole role) -> const CanvasRoleSpec& { return CANVAS_ROLES[indexOf(role)]; }

/// A role of a theme preset: a fixed color and whether (and in which tone) the system accent replaces it
struct RoleColor {
    Color color;
    AccentRule accent;

    bool operator==(const RoleColor&) const = default;
};

namespace CanvasColors {
/// The color of the role given the system accent (if any): the accent in the rule's tone, else the fixed color
inline auto resolve(const RoleColor& value, std::optional<Color> accent) -> Color {
    if (accent && value.accent.use) {
        return Util::shade(*accent, value.accent.shade);
    }
    return value.color;
}

/// Opacity of the filling a renderer draws with the role (see CanvasRoleSpec::fillAlpha)
constexpr auto fillAlpha(CanvasRole role) -> double { return specOf(role).fillAlpha; }
}  // namespace CanvasColors
