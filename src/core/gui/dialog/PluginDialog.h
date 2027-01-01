/*
 * Xournal++
 *
 * Plugin manage dialog
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"

#ifdef ENABLE_PLUGINS

#include <memory>  // for unique_ptr
#include <vector>  // for vector

#include "util/Registration.h"
#include "util/raii/GSourceURef.h"
#include "util/raii/GtkWindowUPtr.h"

#include "PluginDialogEntry.h"  // for PluginDialogEntry

class Control;
class PluginController;

/**
 * Lists the plugins with an on/off switch each. A switch takes effect at once, and it shows what the user chose, also
 * if the plugin does not run (yet).
 */
class PluginDialog {
public:
    PluginDialog(Control* control, PluginController& plugins);

public:
    inline GtkWindow* getWindow() const { return window.get(); }

private:
    void refresh();

    void showSettings(const std::string& id);

    Control* control;
    AdwToastOverlay* toastOverlay;
    PluginController& controller;
    std::vector<std::unique_ptr<PluginDialogEntry>> entries;
    xoj::util::Registration listening;
    xoj::util::GtkWindowUPtr window;
    /// So that what runs is what the rows show
    xoj::util::GSourceURef refreshRunning;
};

#endif
