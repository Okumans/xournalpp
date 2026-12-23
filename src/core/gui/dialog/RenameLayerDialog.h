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
#include "model/PageRef.h"  // for PageRef
#include "util/raii/GtkWindowUPtr.h"

class GladeSearchpath;
class Layer;
class LayerController;
class UndoRedoHandler;

class RenameLayerDialog {
public:
    RenameLayerDialog(GladeSearchpath* gladeSearchPath, UndoRedoHandler* undo, LayerController* lc, Layer* l);
    /// Rename an explicit layerId (0 = Background, 1..N = drawing layer) on `page` without switching the active layer.
    RenameLayerDialog(GladeSearchpath* gladeSearchPath, UndoRedoHandler* undo, LayerController* lc, PageRef page,
                      Layer::Index targetLayerId);

    inline GtkWindow* getWindow() const { return window.get(); }

private:
    void init(GladeSearchpath* gladeSearchPath, const std::string& currentName);

    LayerController* lc;
    UndoRedoHandler* undo;
    Layer* l = nullptr;
    PageRef targetPage;
    Layer::Index targetLayerId = 0;

    xoj::util::GtkWindowUPtr window;
    AdwEntryRow* layerNameEntry = nullptr;
};
