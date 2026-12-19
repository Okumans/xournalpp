/*
 * Xournal++
 *
 * The shape style row: a second header row that edits the selected shapes or the Shape tool
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>       // for array
#include <cstddef>     // for size_t
#include <functional>  // for function
#include <memory>      // for unique_ptr
#include <optional>    // for optional
#include <vector>      // for vector

#include <gtk/gtk.h>  // for GtkWidget, GtkRevealer, GtkBox

#include "control/shapestyle/ShapeStyleModel.h"   // for StyleGroup, ShapeStyleEdit
#include "control/shapestyle/ShapeStyleSource.h"  // for ShapeStyleSource
#include "util/raii/AliveFlag.h"                  // for AliveFlag
#include "util/raii/GObjectSPtr.h"                // for GObjectSPtr

struct Palette;

namespace xoj::shapestyle {

class ShapeStyleBar {
public:
    /// The palette can be replaced at runtime (Preferences): it is read through the getter whenever a popover opens
    using PaletteGetter = std::function<const Palette&()>;

    /// Fills `slot` with the row and subscribes to `source`. The source must outlive the bar.
    ShapeStyleBar(GtkRevealer* revealer, GtkBox* slot, ShapeStyleSource* source, PaletteGetter palette);
    ~ShapeStyleBar();

    ShapeStyleBar(const ShapeStyleBar&) = delete;
    ShapeStyleBar& operator=(const ShapeStyleBar&) = delete;

    /**
     * Reads the source's state: reveals or hides the row, shows the groups that apply and displays the current values.
     * Never emits an edit. Cheap and idempotent: the source may call it several times per change.
     * An open popover closes (and drops an uncommitted slider value) when the mode or the selected elements changed.
     */
    void refresh();

    /// False keeps the row hidden whatever the state: it is never shown without the header bar
    void setAllowed(bool allowed);

    /// The group's widget in the row
    GtkWidget* groupWidget(StyleGroup group) const;

    /**
     * Builds one more instance of the group's controls, bound to the same state as the row's (refresh() updates every
     * instance). The row is built from these; the overflow menu builds a second set.
     */
    GtkWidget* buildGroup(StyleGroup group);

private:
    using State = ShapeStyleSource::State;

    /// A GtkRange that commits once per gesture (see Slider in the .cpp)
    struct Slider;
    /// A popover's palette swatches, rebuilt from the current palette each time the popover opens
    struct SwatchGrid;
    /// Data of a signal handler: the handlers only run while the bar exists
    struct Handler;

    GtkWidget* buildStroke();
    GtkWidget* buildFill();
    GtkWidget* buildWidth();
    GtkWidget* buildLineStyle();
    GtkWidget* buildCorners();
    GtkWidget* buildHeads();
    GtkWidget* buildOpacity();
    GtkWidget* buildOrder();

    /// A linked group of toggle buttons; `isOn` tells which one shows the current value (none: the values differ)
    struct ToggleSpec {
        GtkWidget* content;
        const char* tooltip;
        std::function<bool(const State&)> isOn;
        std::function<ShapeStyleEdit(const State&)> edit;
    };
    GtkWidget* buildToggles(std::vector<ToggleSpec> specs);

    /// A menu button whose popover is `content`; the popover is tracked so refresh() can close it
    GtkWidget* newMenuButton(GtkWidget* content, const char* tooltip, GtkWidget** popoverOut = nullptr);
    Slider* newSlider(double max, double step, std::function<void(double)> live, std::function<void(double)> commit);
    SwatchGrid* newSwatchGrid(std::function<std::optional<Color>(const State&)> current,
                              std::function<void(Color)> picked);

    void onClicked(GtkWidget* button, std::function<void()> fn);
    void onToggledOn(GtkWidget* toggle, std::function<void()> fn);
    void apply(const ShapeStyleEdit& edit);
    void chooseCustomColor(GtkWidget* parent);

    GtkRevealer* revealer;
    GtkBox* slot;
    ShapeStyleSource* source;
    PaletteGetter palette;

    xoj::util::GObjectSPtr<GtkWidget> row;
    std::array<GtkWidget*, 8> groups{};
    std::array<GtkWidget*, 8> separators{};

    /// Updates the controls of every instance to a state
    std::vector<std::function<void(const State&)>> syncers;
    std::vector<GtkPopover*> popovers;
    std::vector<std::unique_ptr<Slider>> sliders;
    std::vector<std::unique_ptr<SwatchGrid>> swatchGrids;
    std::vector<std::unique_ptr<Handler>> handlers;

    State last;
    bool syncing = false;
    bool allowed = true;
    bool destroying = false;
    /// Fill opacity (0-255) for a fill turned on from None; follows the fill-opacity slider
    int fillAlpha = 128;

    xoj::util::GObjectSPtr<GCancellable> colorDialogCancellable;
    xoj::util::AliveFlag alive;
};

}  // namespace xoj::shapestyle
