#include "StyleDialogs.h"

#include <memory>   // for unique_ptr
#include <utility>  // for move

#include "control/ToolHandler.h"             // for ToolHandler
#include "control/actions/ActionDatabase.h"  // for ActionDatabase
#include "control/settings/Settings.h"       // for Settings
#include "gui/FontWindows.h"                 // for shownFont, chosenFont
#include "gui/MainWindow.h"                  // for MainWindow
#include "gui/Toast.h"                       // for showToast
#include "gui/XournalView.h"                 // for XournalView
#include "gui/dialog/SelectOpacityDialog.h"  // for SelectOpacityDialog
#include "model/Font.h"                      // for XojFont
#include "util/PopupWindowWrapper.h"         // for PopupWindowWrapper
#include "util/Stacktrace.h"                 // for Stacktrace
#include "util/Util.h"                       // for argb_to_GdkRGBA
#include "util/i18n.h"                       // for _
#include "util/raii/CStringWrapper.h"        // for OwnedCString
#include "util/raii/GLibGuards.h"            // for GErrorGuard

#include "StyleController.h"  // for StyleController

StyleDialogs::StyleDialogs(Host host, GladeSearchpath* gladeSearchPath, ToolHandler& tools, Settings& settings,
                           StyleController& style):
        host(std::move(host)), gladeSearchPath(gladeSearchPath), toolHandler(tools), settings(settings), style(style) {}

void StyleDialogs::selectAlpha(OpacityFeature feature) {
    int alpha = 0;

    switch (feature) {
        case OPACITY_FILL_PEN:
            alpha = this->toolHandler.getPenFill();
            break;
        case OPACITY_FILL_HIGHLIGHTER:
            alpha = this->toolHandler.getHighlighterFill();
            break;
        case OPACITY_SELECT_PDF_TEXT_MARKER:
            alpha = this->toolHandler.getSelectPDFTextMarkerOpacity();
            break;
        case OPACITY_FILL_SHAPE:
            alpha = this->toolHandler.getShapeFillAlpha();
            break;
        default:
            g_warning("Unhandled OpacityFeature for selectAlpha event: %s", opacityFeatureToString(feature).data());
            Stacktrace::printStacktrace();
            break;
    }
    auto dlg = xoj::popup::PopupWindowWrapper<xoj::popup::SelectOpacityDialog>(
            gladeSearchPath, alpha, feature, aliveFlag.bind([&style = this->style](int alpha, OpacityFeature feature) {
                style.setOpacity(alpha, feature);
            }));
    dlg.show(parentWindow());
}

auto StyleDialogs::parentWindow() const -> GtkWindow* {
    MainWindow* win = host.window();
    return win ? GTK_WINDOW(win->getWindow()) : nullptr;
}

void StyleDialogs::showFontDialog() {
    MainWindow* win = host.window();
    if (!win) {
        return;
    }
    host.actions()->enableAction(Action::SELECT_FONT, false);  // Only one dialog
    if (fontDialogCancellable) {
        g_cancellable_cancel(fontDialogCancellable.get());
    }
    fontDialogCancellable.reset(g_cancellable_new(), xoj::util::adopt);

    xoj::util::GObjectSPtr<GtkFontDialog> dlg(gtk_font_dialog_new(), xoj::util::adopt);
    gtk_font_dialog_set_title(dlg.get(), _("Select font"));
    gtk_font_dialog_set_modal(dlg.get(), true);

    struct FontDialogState {
        xoj::util::AliveToken alive;
        StyleDialogs* self;
        xoj::fonts::Description stored;
    };

    xoj::fonts::Description stored(pango_font_description_from_string(settings.getFont().asString().c_str()));
    const auto initialFont = xoj::fonts::shownFont(stored.get());
    gtk_font_dialog_choose_font(
            dlg.get(), parentWindow(), initialFont.get(), fontDialogCancellable.get(),
            +[](GObject* source, GAsyncResult* res, gpointer data) {
                std::unique_ptr<FontDialogState> state(static_cast<FontDialogState*>(data));
                xoj::util::GErrorGuard err{};
                PangoFontDescription* chosen =
                        gtk_font_dialog_choose_font_finish(GTK_FONT_DIALOG(source), res, xoj::util::out_ptr(err));
                if (!state->alive) {
                    if (chosen) {
                        pango_font_description_free(chosen);
                    }
                    return;
                }
                auto* self = state->self;
                if (chosen) {
                    auto font = xoj::util::OwnedCString::assumeOwnership(pango_font_description_to_string(
                            xoj::fonts::chosenFont(state->stored.get(), chosen).get()));
                    pango_font_description_free(chosen);
                    self->host.actions()->fireChangeActionState(Action::FONT, font.get());
                } else if (err && !g_error_matches(err.get(), GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_DISMISSED) &&
                           !g_error_matches(err.get(), G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
                    g_warning("Select font dialog error: %s", err->message);
                }
                self->fontDialogCancellable.reset();
                self->host.actions()->enableAction(Action::SELECT_FONT, true);
            },
            new FontDialogState{aliveFlag.token(), this, std::move(stored)});
}

void StyleDialogs::beginColorPick() {
    MainWindow* win = host.window();
    if (auto* xournal = win ? win->getXournal() : nullptr) {
        xournal->cancelActiveToolInput();
        xournal->beginColorPick();
        xoj::gui::showToast(win->getToastOverlay(), _("Click the page to pick a color (Esc cancels)"), 3);
    }
}

void StyleDialogs::showColorChooserDialog() {
    MainWindow* win = host.window();
    if (!win) {
        return;
    }
    host.actions()->enableAction(Action::SELECT_COLOR, false);  // Only one dialog
    if (colorDialogCancellable) {
        g_cancellable_cancel(colorDialogCancellable.get());
    }
    colorDialogCancellable.reset(g_cancellable_new(), xoj::util::adopt);

    xoj::util::GObjectSPtr<GtkColorDialog> dlg(gtk_color_dialog_new(), xoj::util::adopt);
    gtk_color_dialog_set_title(dlg.get(), _("Select color"));
    gtk_color_dialog_set_modal(dlg.get(), true);
    gtk_color_dialog_set_with_alpha(dlg.get(), false);

    struct ColorDialogState {
        xoj::util::AliveToken alive;
        StyleDialogs* self;
    };

    GdkRGBA c = Util::argb_to_GdkRGBA(toolHandler.getColor());
    gtk_color_dialog_choose_rgba(
            dlg.get(), parentWindow(), &c, colorDialogCancellable.get(),
            +[](GObject* source, GAsyncResult* res, gpointer data) {
                std::unique_ptr<ColorDialogState> state(static_cast<ColorDialogState*>(data));
                xoj::util::GErrorGuard err{};
                GdkRGBA* chosen =
                        gtk_color_dialog_choose_rgba_finish(GTK_COLOR_DIALOG(source), res, xoj::util::out_ptr(err));
                if (!state->alive) {
                    if (chosen) {
                        gdk_rgba_free(chosen);
                    }
                    return;
                }
                auto* self = state->self;
                if (chosen) {
                    GdkRGBA color = *chosen;
                    gdk_rgba_free(chosen);
                    self->host.actions()->fireChangeActionState(Action::TOOL_COLOR, Util::GdkRGBA_to_rgb(color));
                } else if (err && !g_error_matches(err.get(), GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_DISMISSED) &&
                           !g_error_matches(err.get(), G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
                    g_warning("Select color dialog error: %s", err->message);
                }
                self->colorDialogCancellable.reset();
                self->host.actions()->enableAction(Action::SELECT_COLOR, true);
            },
            new ColorDialogState{aliveFlag.token(), this});
}

StyleDialogs::~StyleDialogs() {
    aliveFlag.invalidate();  // First: closing a dialog may answer at once
    cancel();
}

void StyleDialogs::cancel() {
    if (fontDialogCancellable) {
        g_cancellable_cancel(fontDialogCancellable.get());
        fontDialogCancellable.reset();
    }
    if (colorDialogCancellable) {
        g_cancellable_cancel(colorDialogCancellable.get());
        colorDialogCancellable.reset();
    }
}
