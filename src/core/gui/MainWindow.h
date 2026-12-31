/*
 * Xournal++
 *
 * The Main window
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>       // for array
#include <atomic>      // for atomic_bool
#include <cstddef>     // for size_t
#include <functional>  // for function
#include <memory>      // for unique_ptr
#include <string>      // for string
#include <vector>      // for vector

#include <adwaita.h>      // for AdwOverlaySplitView, AdwToastOverlay, AdwToolbarView
#include <gdk/gdk.h>      // for GdkDrop, GdkMonitor, GdkSurface
#include <glib-object.h>  // for GClosure, GObject, GParamSpec, GValue
#include <glib.h>         // for gpointer, gboolean, gulong
#include <gtk/gtk.h>      // for GtkWidget, GtkWindow, GtkDropTarget

#include "control/settings/SettingsListeners.h"  // for SettingsGroup
#include "util/Point.h"
#include "util/raii/AliveFlag.h"
#include "util/raii/GObjectSPtr.h"

#include "GladeGui.h"            // for GladeGui
#include "ToolbarDefinitions.h"  // for TOOLBAR_DEFINITIONS_LEN
#include "config-features.h"     // for ENABLE_AUDIO

class Control;
class Layout;
class SpinPageAdapter;
class ScrollHandling;
class ToolMenuHandler;
class ToolbarData;
class ToolbarModel;
class SidebarResizer;
class XournalView;
class PdfFloatingToolbox;
class GladeSearchpath;

class Menubar;
class CommandPalette;
class ShortcutSheet;
namespace xoj::stylebar {
class StyleBar;
}

typedef std::array<xoj::util::WidgetSPtr, TOOLBAR_DEFINITIONS_LEN> ToolbarWidgetArray;

class MainWindow: public GladeGui {
public:
    MainWindow(GladeSearchpath* gladeSearchPath, Control* control, GtkApplication* parent);
    ~MainWindow() override;

    void populate(GladeSearchpath* gladeSearchPath);

public:
    GMenuModel* getMenuModel() const;

    void show(GtkWindow* parent) override;

    void toolbarSelected(const std::string& id);
    void toolbarSelected(ToolbarData* d);
    ToolbarData* getSelectedToolbar() const;

private:
    const ToolbarData* clearToolbar();
    void loadToolbar(ToolbarData* d);

public:
    /**
     * reloadToolbars reloads the currently selected toolbar
     *
     * This is especially useful when a change in the SettingsDialog should be reflected right away
     */
    void reloadToolbars();
    /// Takes every control of the audio functions away: menu items, toolbar buttons and the tool which plays
    void removeAudioControls();
    /// The same, once, when the present event is dealt with
    void scheduleToolbarReload();

    void updatePageNumbers(size_t page, size_t pagecount, size_t pdfpage);

    void setMaximized(bool maximized);
    bool isMaximized() const;

    void setFullscreen(bool enabled) const;

    bool isDarkTheme() const;

    XournalView* getXournal() const;

    /// Document name (with a dot when modified) and its folder as tooltip, shown in the status line.
    void setDocumentTitle(const std::string& title, const std::string& subtitle);
    /// After a document finished opening: give the canvas keyboard focus (so single-key tools work at once) unless
    /// the user is typing somewhere (text box, search field, palette).
    void focusCanvasAfterLoad();
    void openCommandPalette();
    void openShortcutSheet();
    void openMainMenu();
    void setSidebarVisible(bool visible);

    /**
     * Whether the split view shows its sidebar. Do not ask whether the sidebar is mapped: before libadwaita 1.6 it
     * stays mapped while hidden.
     */
    bool isSidebarShown() const;
    void setToolbarVisible(bool visible);

    Control* getControl() const;

    PdfFloatingToolbox* getPdfToolbox() const;

    /// The shape style row under the header bar
    xoj::stylebar::StyleBar* getStyleBar() const;

    void updateScrollbarSidebarPosition();

    void setUndoDescription(const std::string& description);
    void setRedoDescription(const std::string& description);

    ToolbarModel* getToolbarModel() const;
    ToolMenuHandler* getToolMenuHandler() const;

    void setDynamicallyGeneratedSubmenuDisabled(bool disabled);

    void updateToolbarMenu();
    void updateColorscheme();
    /// Opt-in: apply the Dark/Light theme preset matching the system style
    void followSystemThemePreset();
    /// Re-resolve the applied theme preset's accent-following colors (the system accent or style changed)
    void refreshCanvasColors();
    /// Add/remove the dark and high-contrast stylesheets to follow AdwStyleManager.
    void updateConditionalCss();

    Layout* getLayout() const;

    [[maybe_unused]] Menubar* getMenubar() const;

    AdwToastOverlay* getToastOverlay() const;

    /**
     * Disable kinetic scrolling if there is a touchscreen device that was manually mapped to another enabled input
     * device class. This is required so the GtkScrolledWindow does not swallow all the events.
     */
    void setGtkTouchscreenScrollingForDeviceMapping();
    void setGtkTouchscreenScrollingEnabled(bool enabled);

    /// Infer the window's DPI from available monitor info and use it to set the default zoom value.
    void setDPI() const;
    /// Hide the canvas until the window's monitor (and so the DPI that sizes the pages) is known
    void hideCanvasUntilDpiKnown();
    void revealCanvas();

private:
#ifdef ENABLE_AUDIO
    /// Looking for the sound devices takes long, so it waits until the window is on the screen
    void lookForAudioDevicesAfterFirstFrame();
#endif
    void initXournalWidget();
    void initHeaderBar();
    /// Keep pages and zoom-to-fit clear of the floating color card.
    void updateCanvasInset();
    /// Show the floating color card only when the window is wide enough and tbLeft1 has items.
    void updateFloatingPaletteVisibility();
    void focusCanvas();
    /// True when keyboard focus sits on a toolbar, header or color card widget (never a text field), or nowhere.
    bool focusIsOnToolChrome();

    void createToolbar();

    /// Brings what depends on the sidebar being on screen up to date
    void onSidebarShownChanged();

    void onMonitorChanged(GdkMonitor* monitor);
    void onSettingsChanged(SettingsGroup changed);
    void disconnectSurfaceMonitor();

    /**
     * Window close Button is pressed
     */
    static gboolean closeRequestCallback(GtkWindow* window, Control* control);

    /**
     * Window is maximized/minimized
     */
    static void windowMaximizedCallback(GObject* window, GParamSpec*, MainWindow* win);

    /**
     * Callbacks for drag & drop onto main window
     */
    static gboolean dropAcceptCallback(GtkDropTarget* target, GdkDrop* drop, MainWindow* win);
    static gboolean dropReceivedCallback(GtkDropTarget* target, const GValue* value, double x, double y,
                                         MainWindow* win);

    /**
     * Load Overall CSS file with custom icons, other styling and potentially, user changes
     */
    void loadMainCSS(GladeSearchpath* gladeSearchPath, const gchar* cssFilename);

private:
    Control* control;

    std::unique_ptr<XournalView> xournal;
    xoj::util::Registration settingsSubscription;
    GtkWidget* winXournal = nullptr;
    std::unique_ptr<ScrollHandling> scrollHandling;

    std::atomic_bool gtkTouchscreenScrollingEnabled{true};

    std::unique_ptr<PdfFloatingToolbox> pdfFloatingToolBox;

    std::unique_ptr<xoj::stylebar::StyleBar> styleBar;

    // Toolbars
    std::unique_ptr<ToolMenuHandler> toolbar;
    ToolbarData* selectedToolbar = nullptr;

    std::unique_ptr<Menubar> menubar;

    bool maximized = false;
    bool darkMode = false;

    ToolbarWidgetArray toolbarWidgets;

    bool compactPalette = false;

    /// The last monitor the window has been moved to -- used for setting dpi
    GdkMonitor* lastMonitor = nullptr;
    GdkSurface* monitoredSurface = nullptr;
    gulong enterMonitorHandlerId = 0;
    guint revealCanvasTimeoutId = 0;

    /// Queued UI-thread work checks this token; it expires with the window, so late callbacks become no-ops.
    xoj::util::AliveFlag aliveFlag;
    bool toolbarReloadPending = false;
    /// Like Util::execInUiThread, but skipped if the MainWindow was destroyed before the idle ran.
    void execInUiThreadSafe(std::function<void()> callback);

    xoj::util::GObjectSPtr<GtkCssProvider> cssProvider;
    xoj::util::GObjectSPtr<GtkCssProvider> darkCssProvider;
    xoj::util::GObjectSPtr<GtkCssProvider> highContrastCssProvider;
    bool darkCssActive = false;
    bool highContrastCssActive = false;
    std::vector<xoj::util::GObjectSPtr<GCancellable>> activeDropCancellables;

    AdwToolbarView* toolbarView = nullptr;
    AdwHeaderBar* headerBar = nullptr;
    GtkLabel* statusFile = nullptr;
    std::unique_ptr<CommandPalette> commandPalette;
    std::unique_ptr<ShortcutSheet> shortcutSheet;
    /// Always-present widget at the top centre of the content: palette, shortcut sheet and the main menu anchor here
    /// (the header bar is hidden in fullscreen/presentation mode)
    GtkWidget* popoverAnchor = nullptr;
    /// The primary menu popover used while the header bar (and so its menu button) is hidden
    GtkWidget* anchoredMainMenu = nullptr;
    AdwToastOverlay* toastOverlay = nullptr;
    AdwOverlaySplitView* splitView = nullptr;
    xoj::util::WidgetSPtr mainContentWidget;
    xoj::util::WidgetSPtr sidebarWidget;
    std::unique_ptr<SidebarResizer> sidebarResizer;
};
