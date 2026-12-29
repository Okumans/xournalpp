/*
 * Xournal++
 *
 * The contextual style bar: a second header row that edits the active text editor, selection, or tool
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>       // for array
#include <cstddef>     // for size_t
#include <cstdint>     // for uint32_t
#include <functional>  // for function
#include <memory>      // for unique_ptr
#include <optional>    // for optional
#include <string>      // for string
#include <vector>      // for vector

#include <gtk/gtk.h>  // for GtkWidget, GtkRevealer, GtkBox

#include "control/stylebar/StyleBarModel.h"   // for StyleGroup, StyleEdit, StyleBarState
#include "control/stylebar/StyleBarSource.h"  // for StyleBarSource
#include "util/raii/AliveFlag.h"              // for AliveFlag
#include "util/raii/GObjectSPtr.h"            // for GObjectSPtr

struct Palette;

namespace xoj::stylebar {

class StyleBar {
public:
    /// The palette can be replaced at runtime (Preferences): it is read through the getter whenever a popover opens
    using PaletteGetter = std::function<const Palette&()>;

    /// Fills `slot` with the row and subscribes to `source`. The source must outlive the bar.
    StyleBar(GtkRevealer* revealer, GtkBox* slot, StyleBarSource* source, PaletteGetter palette);
    ~StyleBar();

    StyleBar(const StyleBar&) = delete;
    StyleBar& operator=(const StyleBar&) = delete;

    /**
     * Reads the source's state: reveals or hides the row, shows the groups that apply and displays the current values.
     * Never emits an edit. Cheap and idempotent: the source may call it several times per change.
     * An open popover closes (and drops an uncommitted slider value) when the context or target changed.
     */
    void refresh();

    /// False keeps the row hidden whatever the state: it is never shown without the header bar
    void setAllowed(bool allowed);

    /**
     * Called when the row is about to hide while the keyboard focus sits in it (or in one of its popovers), or when a
     * popover closes while editing text: the owner moves the focus to the canvas so typing and tool keys keep working.
     */
    void setFocusCanvasCallback(std::function<void()> callback);

    /// The group's widget in the row
    GtkWidget* groupWidget(StyleGroup group) const;
    /// The group's entry in the "⋯" menu: visible while the group applies but does not fit in the row
    GtkWidget* menuGroupWidget(StyleGroup group) const;
    /// The "⋯" button at the end of the row
    GtkWidget* moreButton() const;

    /// Signal handler data held by the bar (stays constant while popovers open and close)
    size_t handlerCount() const { return handlers.size(); }

private:
    /**
     * Where an instance of a group's controls goes. Every group is built twice, by the same function and bound to the
     * same state: in the row and in the "⋯" menu. Both instances live as long as the bar (the row owns them), so the
     * syncers, popovers, sliders and swatch grids they register stay valid.
     */
    enum class Placement { Row, Menu };
    GtkWidget* buildGroup(StyleGroup group, Placement placement);
    /// A dim caption before a control; the menu shows the group's title instead
    void addCaption(GtkWidget* box, const char* text);
    /// The keyboard focus of the window is on a widget of the row or of one of its popovers
    bool focusIsInRow() const;
    GtkWidget* buildMenu();
    void updateMenuRows(uint32_t overflow);

    /// A GtkRange that commits once per gesture (see Slider in the .cpp)
    struct Slider;
    /// A popover's palette swatches, built eagerly and rebuilt when the palette changes
    struct SwatchGrid;
    /// Data of a signal handler: the handlers only run while the bar exists
    struct Handler;
    /// Stacked opacity control: header row ("Opacity" + tabular percentage) over a clean full-width slider
    struct OpacitySection {
        GtkWidget* root = nullptr;
        GtkWidget* valueLabel = nullptr;
        Slider* slider = nullptr;
    };

    GtkWidget* buildStroke();
    GtkWidget* buildFill();
    GtkWidget* buildEraserMode();
    GtkWidget* buildWidth();
    GtkWidget* buildLineStyle();
    GtkWidget* buildDrawingMode();
    GtkWidget* buildCorners();
    GtkWidget* buildPath();
    GtkWidget* buildHeads();
    GtkWidget* buildFont();
    GtkWidget* buildTextStyle();
    GtkWidget* buildTextColor();
    /// The highlight toggle with the arrow that opens its colours
    GtkWidget* newHighlightControl();
    GtkWidget* buildTextAlign();
    GtkWidget* buildOpacity();
    GtkWidget* buildLink();
    GtkWidget* buildAlign();
    /// The buttons for lining up and spacing, and the choice of what to line up with
    GtkWidget* newAlignPanel();
    GtkWidget* buildOrder();

    /// A segmented group of toggle buttons; `isOn` tells which one shows the current value (none: the values differ)
    struct ToggleSpec {
        GtkWidget* content;
        const char* tooltip;
        std::function<bool(const StyleBarState&)> isOn;
        std::function<StyleEdit(const StyleBarState&)> edit;
        /// Without it always
        std::function<bool(const StyleBarState&)> isUsable = {};
    };
    GtkWidget* buildToggles(std::vector<ToggleSpec> specs);

    /// A menu button whose popover is `content`; the popover is tracked so refresh() can close it
    GtkWidget* newMenuButton(GtkWidget* content, const char* tooltip, GtkWidget** popoverOut = nullptr);
    Slider* newSlider(double max, double step, std::function<void(double)> live, std::function<void(double)> commit);
    OpacitySection buildOpacitySection(const char* tooltip, std::function<void(double)> live,
                                       std::function<void(double)> commit);
    /// A colour to pick and its (translated) name
    struct Swatch {
        Color color;
        std::string name;
    };
    /// `colors` is asked whenever the grid is rebuilt
    SwatchGrid* newSwatchGrid(std::function<std::optional<Color>(const StyleBarState&)> current,
                              std::function<void(Color)> picked, std::function<std::vector<Swatch>()> colors,
                              int columns);
    /// The grid of the user's palette
    SwatchGrid* newPaletteGrid(std::function<std::optional<Color>(const StyleBarState&)> current,
                               std::function<void(Color)> picked);
    /// An icon and a text; `icon` may be any widget
    GtkWidget* newActionButton(const char* name, GtkWidget* icon, const char* text, const char* tooltip);

    void onClicked(GtkWidget* button, std::function<void()> fn);
    void onToggled(GtkWidget* toggle, std::function<void(bool)> fn);
    void onToggledOn(GtkWidget* toggle, std::function<void()> fn);
    void scheduleFocusCanvas();
    void apply(const StyleEdit& edit);
    /**
     * A menu button showing a colour (a dot, or "—" where elements differ). Its popover holds the palette swatches
     * and a "Custom Color…" entry; a pick applies `edit(color)`. Shared by the Stroke and TextColor groups.
     */
    GtkWidget* newColorButton(const char* tooltip, std::function<std::optional<Color>(const StyleBarState&)> current,
                              std::function<StyleEdit(Color)> edit);
    /// `withAlpha`: the dialog offers the opacity too. Otherwise the colour passed to `edit` is opaque.
    void chooseCustomColor(GtkWidget* parent, std::optional<Color> initial, std::function<StyleEdit(Color)> edit,
                           bool withAlpha = false);
    void chooseFontFamily(GtkWidget* parent, std::optional<std::string> initialFamily);

    GtkRevealer* revealer;
    GtkBox* slot;
    StyleBarSource* source;
    PaletteGetter palette;

    /// An XojStyleRowBox
    xoj::util::GObjectSPtr<GtkWidget> row;
    std::array<GtkWidget*, STYLE_GROUP_COUNT> groups{};
    std::array<GtkWidget*, STYLE_GROUP_COUNT> menuRows{};
    GtkWidget* more = nullptr;
    GtkPopover* morePopover = nullptr;
    /// The placement of the group being built (buildGroup)
    Placement building = Placement::Row;

    std::function<void()> focusCanvas;
    gulong childRevealedHandlerId = 0;

    /// Updates the controls of every instance to a state
    std::vector<std::function<void(const StyleBarState&)>> syncers;
    std::vector<GtkPopover*> popovers;
    std::vector<std::unique_ptr<Slider>> sliders;
    std::vector<std::unique_ptr<SwatchGrid>> swatchGrids;
    std::vector<std::unique_ptr<Handler>> handlers;

    StyleBarState last;
    bool syncing = false;
    bool allowed = true;
    bool destroying = false;
    /// Fill opacity (0-255) for a shape fill turned on from None; follows the fill-opacity slider
    int fillAlpha = 128;

    xoj::util::GObjectSPtr<GCancellable> colorDialogCancellable;
    xoj::util::GObjectSPtr<GCancellable> fontDialogCancellable;
    xoj::util::AliveFlag alive;
};

}  // namespace xoj::stylebar
