/*
 * Xournal++
 *
 * The contextual style bar: a second header row that edits the active text editor, selection, or tool
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>     // for size_t
#include <functional>  // for function
#include <memory>      // for shared_ptr, unique_ptr
#include <optional>    // for optional
#include <string>      // for string
#include <utility>     // for pair
#include <variant>     // for variant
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

    /// The signal handlers of the bar which are there (stays constant while popovers open and close)
    size_t handlerCount() const { return *handlers; }

private:
    friend struct StyleBarTestPeer;

    /// Where an instance of a group's controls goes
    enum class Placement { Row, Menu };
    /// What a group is for: something the application knows, or an option of the tool
    using Subject = std::variant<StyleGroup, std::shared_ptr<StyleOption>>;
    /// One instance of the controls of a group, and all that works for it (see the .cpp)
    struct Controls;
    /// What the control of an option uses of the bar
    class OptionHost;
    /**
     * Every group is built twice, by the same function and bound to the same state: in the row and in the "⋯" menu.
     * What an instance registers while it is built (syncers, popovers, sliders, handlers) ends with it.
     */
    struct Group {
        Subject subject;
        std::shared_ptr<Controls> row;
        std::shared_ptr<Controls> menu;
        /// The line in the menu: the title and the controls
        GtkWidget* menuEntry = nullptr;
    };
    /// Adds a group behind those which are there
    void addGroup(Subject subject);
    /// Takes a group out, with its open popovers. A value which was not committed is dropped
    void removeGroup(const Subject& subject);
    const Group* findGroup(const Subject& subject) const;
    std::shared_ptr<Controls> buildGroup(const Subject& subject, Placement placement);
    GtkWidget* buildContent(StyleGroup group);
    GtkWidget* buildOption(const std::shared_ptr<StyleOption>& option);
    GtkWidget* buildMenuEntry(const Subject& subject, GtkWidget* controls);
    /// Makes the groups of the options which are new, and ends those which are gone
    void updateOptions(const std::vector<std::shared_ptr<StyleOption>>& wanted);
    /// Hides the widgets of groups which ended, and takes them away from the main loop: one of them may be in the
    /// middle of its signal, if the change came from there
    void removeEnded();
    /// Those of all groups and those of the bar itself
    std::vector<std::shared_ptr<Controls>> allControls() const;
    /// A dim caption before a control; the menu shows the group's title instead
    void addCaption(GtkWidget* box, const char* text);
    /// The keyboard focus of the window is on a widget of the row or of one of its popovers
    bool focusIsInRow() const;
    /// The menu has the groups which apply but do not fit in the row
    void updateMenuRows();

    /// A GtkRange that commits once per gesture (see Slider in the .cpp)
    struct Slider;
    /// A popover's palette swatches, built eagerly and rebuilt when the palette changes
    struct SwatchGrid;
    /// Stacked opacity control: header row ("Opacity" + tabular percentage) over a clean full-width slider
    struct OpacitySection {
        GtkWidget* root = nullptr;
        GtkWidget* valueLabel = nullptr;
        std::shared_ptr<Slider> slider;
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
    std::shared_ptr<Slider> newSlider(double min, double max, double step, std::function<void(double)> live,
                                      std::function<void(double)> commit);
    /// The pointer went down on a slider, or up. For tests, which cannot make such an event
    void holdSlider(GtkRange* range, bool down);
    OpacitySection buildOpacitySection(const char* tooltip, std::function<void(double)> live,
                                       std::function<void(double)> commit);
    /// A colour to pick and its (translated) name
    struct Swatch {
        Color color;
        std::string name;
    };
    /// `colors` is asked whenever the grid is rebuilt
    std::shared_ptr<SwatchGrid> newSwatchGrid(std::function<std::optional<Color>(const StyleBarState&)> current,
                                              std::function<void(Color)> picked,
                                              std::function<std::vector<Swatch>()> colors, int columns);
    /// The grid of the user's palette
    std::shared_ptr<SwatchGrid> newPaletteGrid(std::function<std::optional<Color>(const StyleBarState&)> current,
                                               std::function<void(Color)> picked);
    /// An icon and a text; `icon` may be any widget
    GtkWidget* newActionButton(const char* name, GtkWidget* icon, const char* text, const char* tooltip);

    void onClicked(GtkWidget* button, std::function<void()> fn);
    void onToggled(GtkWidget* toggle, std::function<void(bool)> fn);
    void scheduleFocusCanvas();
    void apply(const StyleEdit& edit);
    /// The name in the palette, or the number
    std::string colorName(Color color) const;

    /**
     * A menu button showing a colour (a dot, or "—" where elements differ). Its popover holds the palette swatches
     * and a "Custom Color…" entry. Shared by the Stroke and TextColor groups and the options.
     */
    GtkWidget* newColorButton(const char* name, const char* tooltip,
                              std::function<std::optional<Color>(const StyleBarState&)> current,
                              std::function<void(Color)> picked);
    /// The window closes with `owner`. `withAlpha`: it offers the opacity too. Otherwise the colour is opaque.
    void chooseCustomColor(const std::weak_ptr<Controls>& owner, std::optional<Color> initial,
                           std::function<void(Color)> picked, bool withAlpha = false);
    void chooseFontFamily(const std::weak_ptr<Controls>& owner, std::optional<std::string> initialFamily);

    GtkRevealer* revealer;
    GtkBox* slot;
    StyleBarSource* source;
    PaletteGetter palette;

    /// An XojStyleRowBox
    xoj::util::GObjectSPtr<GtkWidget> row;
    std::vector<Group> groups;
    /// Row and menu: they slide out with the bar
    std::vector<std::pair<GtkWidget*, GtkWidget*>> ended;
    GtkWidget* more = nullptr;
    GtkPopover* morePopover = nullptr;
    GtkBox* menuList = nullptr;
    /// The titles in the menu take one column
    xoj::util::GObjectSPtr<GtkSizeGroup> menuTitles;
    /// What belongs to no group: the menu itself
    std::shared_ptr<Controls> own;
    /// The instance which is being built: what the functions above register is a part of it
    std::shared_ptr<Controls> building;
    std::shared_ptr<size_t> handlers = std::make_shared<size_t>(0);

    std::function<void()> focusCanvas;
    gulong childRevealedHandlerId = 0;

    StyleBarState last;
    bool syncing = false;
    bool allowed = true;
    bool destroying = false;
    /// Fill opacity (0-255) for a shape fill turned on from None; follows the fill-opacity slider
    int fillAlpha = 128;

    xoj::util::AliveFlag alive;
};

}  // namespace xoj::stylebar
