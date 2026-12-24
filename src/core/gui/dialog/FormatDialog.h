/*
 * Xournal++
 *
 * Dialog to choose a paper size that no page has yet, such as the one of new pages. For pages, see PageTransformDialog.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function

#include <gtk/gtk.h>  // for GtkWindow

#include "gui/Builder.h"                // for Builder
#include "gui/widgets/PaperSizePane.h"  // for PaperSizePane
#include "util/raii/GtkWindowUPtr.h"    // for GtkWindowUPtr

class GladeSearchpath;
class Settings;

namespace xoj::popup {
class FormatDialog {
public:
    FormatDialog(GladeSearchpath* gladeSearchPath, Settings* settings, double width, double height,
                 std::function<void(double w, double h)> callback);

    inline GtkWindow* getWindow() const { return window.get(); }

private:
    static void drawPreview(GtkDrawingArea* area, cairo_t* cr, int width, int height, gpointer self);

    Builder builder;
    PaperSizePane pane;
    xoj::util::GtkWindowUPtr window;
    std::function<void(double w, double h)> callbackFun;
};
};  // namespace xoj::popup
