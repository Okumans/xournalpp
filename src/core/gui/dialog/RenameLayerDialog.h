/*
 * Xournal++
 *
 * The rename layer dialog
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <adwaita.h>
#include <gtk/gtk.h>

#include "model/Layer.h"    // for Layer::Index
#include "util/raii/GtkWindowUPtr.h"

class GladeSearchpath;
class LayerController;

class RenameLayerDialog {
public:
    /// Rename an explicit layerId (0 = Background, 1..N = drawing layer) of the current page without switching the
    /// active layer.
    RenameLayerDialog(GladeSearchpath* gladeSearchPath, LayerController* lc, Layer::Index targetLayerId);

    inline GtkWindow* getWindow() const { return window.get(); }

private:
    void init(GladeSearchpath* gladeSearchPath, const std::string& currentName);

    LayerController* lc;
    Layer::Index targetLayerId = 0;

    xoj::util::GtkWindowUPtr window;
    AdwEntryRow* layerNameEntry = nullptr;
};
