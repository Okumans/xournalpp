/*
 * Xournal++
 *
 * Asks the user for a font, a color or an opacity, and hands over what was chosen
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function

#include <gio/gio.h>  // for GCancellable
#include <gtk/gtk.h>  // for GtkWindow

#include "control/ToolEnums.h"      // for OpacityFeature
#include "util/raii/AliveFlag.h"    // for AliveFlag
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr

class ActionDatabase;
class GladeSearchpath;
class MainWindow;
class Settings;
class StyleController;
class ToolHandler;

class StyleDialogs final {
public:
    /// The window may not be there yet, or any more: asked each time
    struct Host {
        std::function<MainWindow*()> window;
        std::function<ActionDatabase*()> actions;
    };

    StyleDialogs(Host host, GladeSearchpath* gladeSearchPath, ToolHandler& tools, Settings& settings,
                 StyleController& style);
    ~StyleDialogs();

    void showFontDialog();
    void showColorChooserDialog();
    void selectAlpha(OpacityFeature feature);
    /// Eyedropper: the next click on a page sets the tool color to the color rendered under the pointer
    void beginColorPick();

    /// Closes the dialogs: the window goes away
    void cancel();

private:
    GtkWindow* parentWindow() const;

    Host host;
    GladeSearchpath* gladeSearchPath;
    ToolHandler& toolHandler;
    Settings& settings;
    StyleController& style;
    xoj::util::GObjectSPtr<GCancellable> fontDialogCancellable;
    xoj::util::GObjectSPtr<GCancellable> colorDialogCancellable;
    xoj::util::AliveFlag aliveFlag;
};
