#include "MainWindow.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <adwaita.h>
#include <gdk-pixbuf/gdk-pixbuf.h>  // for gdk_pixbuf_new_from_stream
#include <gdk/gdk.h>                // for gdk_display_get_default
#include <gio/gio.h>                // for g_cancellable_is_cancelled
#include <gtk/gtk.h>

#include "control/AudioController.h"         // for AudioController
#include "control/ClipboardController.h"     // for ClipboardController
#include "control/Control.h"                 // for Control
#include "control/DeviceListHelper.h"        // for getSourceMapping
#include "control/ScrollHandler.h"           // for ScrollHandler
#include "control/actions/ActionDatabase.h"  // for ActionDatabase
#include "control/events/AppEvents.h"        // for AppEvents
#include "control/files/DocumentOpener.h"    // for DocumentOpener
#include "control/jobs/XournalScheduler.h"   // for XournalScheduler
#include "control/layer/LayerController.h"   // for LayerController
#include "control/pages/PageController.h"
#include "control/settings/Settings.h"       // for Settings
#include "control/settings/SettingsEnums.h"  // for SCROLLBAR_HIDE_HORIZONTAL
#include "control/settings/ThemePreset.h"
#include "control/stylebar/StyleBarController.h"        // for StyleBarController
#include "control/zoom/ZoomControl.h"                   // for ZoomControl
#include "gui/CommandPalette.h"                         // for CommandPalette
#include "gui/GladeGui.h"                               // for GladeGui
#include "gui/Layout.h"                                 // for Layout
#include "gui/PdfFloatingToolbox.h"                     // for PdfFloatingToolbox
#include "gui/SearchBar.h"                              // for SearchBar
#include "gui/ShortcutSheet.h"                          // for ShortcutSheet
#include "gui/Toast.h"                                  // for showToast, showLongToast
#include "gui/inputdevices/BareKeyShortcuts.h"          // for handleBareKey
#include "gui/inputdevices/InputEvents.h"               // for INPUT_DEVICE_TOUCHSCREEN
#include "gui/menus/menubar/Menubar.h"                  // for Menubar
#include "gui/menus/menubar/ToolbarSelectionSubmenu.h"  // for ToolbarSelectionSubmenu
#include "gui/scroll/ScrollHandling.h"                  // for ScrollHandling
#include "gui/sidebar/Sidebar.h"                        // for Sidebar
#include "gui/sidebar/SidebarResizer.h"                 // for SidebarResizer
#include "gui/stylebar/StyleBar.h"                      // for StyleBar
#include "gui/toolbarMenubar/ToolMenuHandler.h"         // for ToolMenuHandler
#include "gui/toolbarMenubar/model/ColorPalette.h"      // for Palette
#include "gui/toolbarMenubar/model/ToolbarData.h"       // for ToolbarData
#include "gui/toolbarMenubar/model/ToolbarModel.h"      // for ToolbarModel
#include "gui/widgets/SpinPageAdapter.h"                // for SpinPageAdapter
#include "gui/widgets/XournalWidget.h"                  // for gtk_xournal_get_layout
#include "model/Image.h"                                // for Image
#include "model/ImageCodec.h"                           // for probeEncodedImage
#include "plugin/PluginController.h"                    // for PluginController
#include "util/GtkUtil.h"                               // for getWidgetDPI
#include "util/PathUtil.h"                              // for getConfigFile
#include "util/StringUtils.h"                           // for char_cast
#include "util/Util.h"                                  // for execInUiThread, npos
#include "util/XojMsgBox.h"                             // for XojMsgBox
#include "util/glib_casts.h"                            // for wrap_for_once_v
#include "util/i18n.h"                                  // for FS, _F
#include "util/raii/CStringWrapper.h"
#include "util/raii/GLibGuards.h"
#include "util/raii/GSourceURef.h"
#include "util/raii/GVariantSPtr.h"

#include "GladeSearchpath.h"     // for GladeSearchpath
#include "TextFieldKeys.h"       // for giveTextFieldsTheirKeys
#include "ToolbarDefinitions.h"  // for TOOLBAR_DEFINITIONS
#include "XournalView.h"         // for XournalView
#include "config-dev.h"          // for TOOLBAR_CONFIG
#include "filesystem.h"          // for path, exists

using std::string;

namespace {

void registerMenuAccelerators(GtkApplication* application, GMenuModel* model) {
    for (int i = 0; i < g_menu_model_get_n_items(model); ++i) {
        for (const char* link: {G_MENU_LINK_SECTION, G_MENU_LINK_SUBMENU}) {
            xoj::util::GObjectSPtr<GMenuModel> child(g_menu_model_get_item_link(model, i, link), xoj::util::adopt);
            if (child) {
                registerMenuAccelerators(application, child.get());
            }
        }

        xoj::util::GVariantSPtr accel(g_menu_model_get_item_attribute_value(model, i, "accel", G_VARIANT_TYPE_STRING),
                                      xoj::util::adopt);
        xoj::util::GVariantSPtr action(
                g_menu_model_get_item_attribute_value(model, i, G_MENU_ATTRIBUTE_ACTION, G_VARIANT_TYPE_STRING),
                xoj::util::adopt);
        if (!accel || !action) {
            continue;
        }
        xoj::util::GVariantSPtr target(
                g_menu_model_get_item_attribute_value(model, i, G_MENU_ATTRIBUTE_TARGET, nullptr), xoj::util::adopt);
        auto name = xoj::util::OwnedCString::assumeOwnership(
                g_action_print_detailed_name(g_variant_get_string(action.get(), nullptr), target.get()));
        const char* shortcuts[] = {g_variant_get_string(accel.get(), nullptr), nullptr};
        gtk_application_set_accels_for_action(application, name.get(), shortcuts);
    }
}

void themeCallback(GObject*, GParamSpec*, gpointer data) {
    auto* win = static_cast<MainWindow*>(data);
    win->updateColorscheme();
    win->followSystemThemePreset();
    win->refreshCanvasColors();
}

constexpr gsize MAX_DROP_FILE_BYTES = 64UL * 1024UL * 1024UL;
constexpr gsize DROP_CHUNK_BYTES = 256UL * 1024UL;
constexpr size_t MAX_DROPPED_FILES = 20;
constexpr double DROP_CASCADE_STEP_X = 24.0;
constexpr double DROP_CASCADE_STEP_Y = 20.0;

struct DropBatchState {
    MainWindow* win = nullptr;
    xoj::util::AliveToken alive;
    size_t pending = 0;
    size_t skippedTooMany = 0;
    size_t skippedTooLarge = 0;
    size_t skippedDamaged = 0;
    size_t skippedNotebooks = 0;
    /// The only file, if its extension is that of neither a picture nor a format. It is tried as a picture all the same
    std::optional<fs::path> unknown;
    std::vector<std::unique_ptr<Image>> loadedImages;

    DropBatchState(MainWindow* win, xoj::util::AliveToken alive, size_t count, size_t skippedTooMany):
            win(win), alive(std::move(alive)), pending(count), skippedTooMany(skippedTooMany), loadedImages(count) {}
};

struct DropFileAsyncState {
    std::shared_ptr<DropBatchState> batch;
    size_t slot = 0;
    xoj::util::GObjectSPtr<GCancellable> cancellable;
    xoj::util::GObjectSPtr<GInputStream> stream;
    GByteArray* data = nullptr;
    xoj::util::GSourceURef timeoutId;
    bool timedOut = false;

    DropFileAsyncState(std::shared_ptr<DropBatchState> batch, size_t slot,
                       xoj::util::GObjectSPtr<GCancellable> cancellable):
            batch(std::move(batch)), slot(slot), cancellable(std::move(cancellable)), data(g_byte_array_new()) {}

    ~DropFileAsyncState() {
        timeoutId.cancel();
        if (data) {
            g_byte_array_free(data, TRUE);
            data = nullptr;
        }
    }
};

std::unique_ptr<Image> buildDecodedDropImage(std::string data) {
    auto image = std::make_unique<Image>();
    image->setImage(std::move(data));
    if (auto error = image->renderBuffer(); error.has_value()) {
        g_warning("Failed to decode dropped image: %s", error->c_str());
        return nullptr;
    }
    return image;
}

void finishDrop(const std::shared_ptr<DropBatchState>& batch) {
    if (!batch->alive) {
        return;
    }
    Control* control = batch->win->getControl();
    if (control->isBlocked()) {
        // A job has started since: it reads the document
        control->runWhenUnblocked([batch] { finishDrop(batch); });
        return;
    }
    if (batch->unknown && !batch->loadedImages.front()) {
        control->getDocumentOpener().showUnknownExtension(*batch->unknown);
        return;
    }

    size_t inserted = 0;
    for (auto& img: batch->loadedImages) {
        if (!img) {
            continue;
        }
        control->getClipboardController().insertImage(std::move(img),
                                                      static_cast<double>(inserted) * DROP_CASCADE_STEP_X,
                                                      static_cast<double>(inserted) * DROP_CASCADE_STEP_Y);
        ++inserted;
    }

    if (batch->skippedTooMany == 0 && batch->skippedTooLarge == 0 && batch->skippedDamaged == 0 &&
        batch->skippedNotebooks == 0) {
        return;
    }

    std::vector<std::string> reasons;
    if (batch->skippedTooMany > 0) {
        reasons.push_back(FS(_F("{1} file(s) skipped: at most {2} files can be dropped at once.") %
                             batch->skippedTooMany % MAX_DROPPED_FILES));
    }
    if (batch->skippedTooLarge > 0) {
        reasons.push_back(FS(_F("{1} file(s) skipped: exceeds the {2} MiB size limit.") % batch->skippedTooLarge %
                             (MAX_DROP_FILE_BYTES / (1024UL * 1024UL))));
    }
    if (batch->skippedDamaged > 0) {
        reasons.push_back(FS(_F("{1} file(s) skipped: not a supported or readable image.") % batch->skippedDamaged));
    }
    if (batch->skippedNotebooks > 0) {
        reasons.push_back(FS(_F("{1} file(s) skipped: a notebook, a PDF or another document is opened only if it is "
                                "dropped alone.") %
                             batch->skippedNotebooks));
    }

    std::string body;
    for (size_t i = 0; i < reasons.size(); ++i) {
        if (i > 0) {
            body += '\n';
        }
        body += reasons[i];
    }

    const std::string title =
            (inserted == 0) ? _("Could not insert dropped files") : _("Some dropped files were skipped");
    XojMsgBox::showMessageToUser(GTK_WINDOW(batch->win->getWindow()), title, body, GTK_MESSAGE_WARNING);
}

void finishDropSlot(const std::shared_ptr<DropBatchState>& batch) {
    if (!batch || batch->pending == 0) {
        return;
    }
    if (--batch->pending == 0) {
        finishDrop(batch);
    }
}

bool hasNameOfAPicture(const fs::path& file) {
    const auto name = Util::toDisplayName(file.filename());
    const auto type = xoj::util::OwnedCString::assumeOwnership(g_content_type_guess(name.c_str(), nullptr, 0, nullptr));
    const auto mime = xoj::util::OwnedCString::assumeOwnership(g_content_type_get_mime_type(type.get()));
    return mime && std::string_view(mime.get()).starts_with("image/");
}

/// A job or an import would work with another document than the one it was started for
std::string whyNothingCanBeDropped(const Control& control) {
    if (const auto file = control.getDocumentOpener().getImportedFile(); !file.empty()) {
        return FS(_F("Wait until {1} is open.") % Util::toDisplayName(file.filename()));
    }
    return control.isBlocked() ? _("Xournal++ is still busy. Drop it again in a moment.") : "";
}

void readNextDropChunk(DropFileAsyncState* st);

void onDropPixbufReady(GObject* source, GAsyncResult* res, gpointer userData) {
    std::unique_ptr<DropFileAsyncState> st(static_cast<DropFileAsyncState*>(userData));
    st->timeoutId.cancel();
    xoj::util::GErrorGuard err{};
    xoj::util::GObjectSPtr<GdkPixbuf> pixbuf(gdk_pixbuf_new_from_stream_finish(res, xoj::util::out_ptr(err)),
                                             xoj::util::adopt);
    auto batch = st->batch;
    const size_t slot = st->slot;
    const bool timedOut = st->timedOut;
    st.reset();

    if (!batch->alive) {
        return;
    }
    if (pixbuf) {
        xoj::util::GObjectSPtr<GdkPixbuf> oriented(gdk_pixbuf_apply_embedded_orientation(pixbuf.get()),
                                                   xoj::util::adopt);
        gchar* png = nullptr;
        gsize size = 0;
        xoj::util::GErrorGuard saveErr{};
        if (oriented &&
            gdk_pixbuf_save_to_buffer(oriented.get(), &png, &size, "png", xoj::util::out_ptr(saveErr), nullptr)) {
            std::string pngData(png, size);
            g_free(png);
            if (auto image = buildDecodedDropImage(std::move(pngData))) {
                batch->loadedImages[slot] = std::move(image);
                finishDropSlot(batch);
                return;
            }
        } else if (saveErr) {
            g_warning("Failed to convert dropped image to PNG: %s", saveErr->message);
        }
        ++batch->skippedDamaged;
    } else {
        const bool cancelled = err && g_error_matches(err.get(), G_IO_ERROR, G_IO_ERROR_CANCELLED);
        if (err && !cancelled) {
            g_warning("Failed to decode dropped image: %s", err->message);
        }
        if (!cancelled || timedOut) {
            ++batch->skippedDamaged;
        }
    }
    finishDropSlot(batch);
    (void)source;
}

void onDropChunkReady(GObject* source, GAsyncResult* res, gpointer userData) {
    auto* st = static_cast<DropFileAsyncState*>(userData);
    xoj::util::GErrorGuard err{};
    GBytes* chunk = g_input_stream_read_bytes_finish(G_INPUT_STREAM(source), res, xoj::util::out_ptr(err));

    if (!st->batch->alive) {
        if (chunk) {
            g_bytes_unref(chunk);
        }
        g_input_stream_close_async(st->stream.get(), G_PRIORITY_DEFAULT, nullptr, nullptr, nullptr);
        delete st;
        return;
    }

    if (err) {
        const bool cancelled = g_error_matches(err.get(), G_IO_ERROR, G_IO_ERROR_CANCELLED);
        if (!cancelled) {
            g_warning("Failed to read dropped file: %s", err->message);
        }
        auto batch = st->batch;
        if (!cancelled || st->timedOut) {
            ++batch->skippedDamaged;
        }
        g_input_stream_close_async(st->stream.get(), G_PRIORITY_DEFAULT, nullptr, nullptr, nullptr);
        delete st;
        finishDropSlot(batch);
        return;
    }

    if (g_bytes_get_size(chunk) == 0) {
        g_bytes_unref(chunk);
        g_input_stream_close_async(st->stream.get(), G_PRIORITY_DEFAULT, nullptr, nullptr, nullptr);
        GBytes* allBytes = g_byte_array_free_to_bytes(st->data);
        st->data = nullptr;

        gsize totalLen = 0;
        const void* raw = g_bytes_get_data(allBytes, &totalLen);
        const std::string_view view(raw ? static_cast<const char*>(raw) : "", raw ? totalLen : 0);
        if (view.empty()) {
            g_bytes_unref(allBytes);
            auto batch = st->batch;
            ++batch->skippedDamaged;
            delete st;
            finishDropSlot(batch);
            return;
        }
        if (xoj::media::probeEncodedImage(view).isKnown()) {
            // Preserve the file's original encoded bytes (animations, JPEG compression, EXIF orientation on decode).
            std::string owned(view);
            g_bytes_unref(allBytes);
            auto batch = st->batch;
            const size_t slot = st->slot;
            delete st;
            if (auto image = buildDecodedDropImage(std::move(owned))) {
                batch->loadedImages[slot] = std::move(image);
            } else {
                ++batch->skippedDamaged;
            }
            finishDropSlot(batch);
            return;
        }

        // Format not natively stored by ImageCodec: decode via GdkPixbuf and store as PNG.
        xoj::util::GObjectSPtr<GInputStream> memIn(g_memory_input_stream_new_from_bytes(allBytes), xoj::util::adopt);
        g_bytes_unref(allBytes);
        gdk_pixbuf_new_from_stream_async(memIn.get(), st->cancellable.get(), onDropPixbufReady, st);
        return;
    }

    gsize len = 0;
    const void* ptr = g_bytes_get_data(chunk, &len);
    if (st->data->len + len > MAX_DROP_FILE_BYTES) {
        g_warning("Dropped file exceeds maximum allowed size (%zu bytes); ignoring", MAX_DROP_FILE_BYTES);
        g_bytes_unref(chunk);
        auto batch = st->batch;
        ++batch->skippedTooLarge;
        g_input_stream_close_async(st->stream.get(), G_PRIORITY_DEFAULT, nullptr, nullptr, nullptr);
        delete st;
        finishDropSlot(batch);
        return;
    }

    g_byte_array_append(st->data, static_cast<const guint8*>(ptr), static_cast<guint>(len));
    g_bytes_unref(chunk);
    readNextDropChunk(st);
}

void readNextDropChunk(DropFileAsyncState* st) {
    g_input_stream_read_bytes_async(st->stream.get(), DROP_CHUNK_BYTES, G_PRIORITY_DEFAULT, st->cancellable.get(),
                                    onDropChunkReady, st);
}

void onDropFileReadReady(GObject* source, GAsyncResult* res, gpointer userData) {
    auto* st = static_cast<DropFileAsyncState*>(userData);
    xoj::util::GErrorGuard err{};
    xoj::util::GObjectSPtr<GFileInputStream> fileIn(g_file_read_finish(G_FILE(source), res, xoj::util::out_ptr(err)),
                                                    xoj::util::adopt);
    if (!st->batch->alive) {
        delete st;
        return;
    }
    if (!fileIn) {
        const bool cancelled = err && g_error_matches(err.get(), G_IO_ERROR, G_IO_ERROR_CANCELLED);
        if (err && !cancelled) {
            g_warning("Failed to open dropped file: %s", err->message);
        }
        auto batch = st->batch;
        if (!cancelled || st->timedOut) {
            ++batch->skippedDamaged;
        }
        delete st;
        finishDropSlot(batch);
        return;
    }
    st->stream.reset(G_INPUT_STREAM(fileIn.release()), xoj::util::adopt);
    readNextDropChunk(st);
}

/**
 * GTK has no DPI in a session without a settings portal and without GNOME's desktop schemas. It draws text at 96 then,
 * but libadwaita before 1.7 takes it for 0, so that no breakpoint given in sp ever applies.
 */
void ensureDpi() {
    GtkSettings* settings = gtk_settings_get_default();
    int dpi = 0;
    g_object_get(settings, "gtk-xft-dpi", &dpi, nullptr);
    if (dpi <= 0) {
        g_object_set(settings, "gtk-xft-dpi", 96 * PANGO_SCALE, nullptr);
    }
}
}  // namespace

MainWindow::MainWindow(GladeSearchpath* gladeSearchPath, Control* control, GtkApplication* parent):
        GladeGui(gladeSearchPath, "main.ui", "mainWindow"),
        control(control),
        toolbar(std::make_unique<ToolMenuHandler>(control, this)),
        menubar(std::make_unique<Menubar>()) {
    gtk_window_set_application(GTK_WINDOW(getWindow()), parent);
    ensureDpi();

    toolbarView = ADW_TOOLBAR_VIEW(get("toolbarView"));
    popoverAnchor = get("popoverAnchor");
    toastOverlay = ADW_TOAST_OVERLAY(get("toastOverlay"));
    splitView = ADW_OVERLAY_SPLIT_VIEW(get("splitView"));
    mainContentWidget.reset(get("boxContents"), xoj::util::ref);
    sidebarWidget.reset(get("sidebar"), xoj::util::ref);
    sidebarResizer = std::make_unique<SidebarResizer>(splitView, get("sidebarResizeHandle"), control->getSettings());

    loadMainCSS(gladeSearchPath, "xournalpp.css");

    GtkOverlay* overlay = GTK_OVERLAY(get("mainOverlay"));
    this->pdfFloatingToolBox = std::make_unique<PdfFloatingToolbox>(this, overlay);

    for (size_t i = 0; i < TOOLBAR_DEFINITIONS_LEN; i++) {
        this->toolbarWidgets[i].reset(get(TOOLBAR_DEFINITIONS[i].guiName), xoj::util::ref);
    }

    initXournalWidget();
    initHeaderBar();
    xoj::keys::giveTextFieldsTheirKeys(GTK_WINDOW(this->window));
    styleBar = std::make_unique<xoj::stylebar::StyleBar>(
            GTK_REVEALER(get("styleBarRevealer")), GTK_BOX(get("styleBarSlot")), control->getStyleBarController(),
            [control]() -> const Palette& { return control->getPalette(); });

    // The row about to hide while it holds the keyboard: the canvas takes it, or the tool keys would stop working
    styleBar->setFocusCanvasCallback([this]() { this->focusCanvas(); });

    // Keys that reach the window unhandled while a toolbar button has focus: Esc hands the keyboard back to the
    // canvas, and the bare tool keys (P, R, 1-0, [ ] ...) work as if the canvas had focus.
    {
        GtkEventController* keys = gtk_event_controller_key_new();
        gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_BUBBLE);
        g_signal_connect(keys, "key-pressed",
                         G_CALLBACK(+[](GtkEventControllerKey*, guint keyval, guint keycode, GdkModifierType state,
                                        gpointer self) -> gboolean {
                             auto* win = static_cast<MainWindow*>(self);
                             if (!win->focusIsOnToolChrome()) {
                                 return false;
                             }
                             const auto mods = state & gtk_accelerator_get_default_mod_mask();
                             if (keyval == GDK_KEY_Escape && mods == 0) {
                                 // Do what Esc does on the canvas too (e.g. after picking a font while typing,
                                 // the keyboard is on the font button but Esc is meant for the text box).
                                 if (win->control->getTextEditor()) {
                                     win->xournal->endTextAllPages();
                                 } else if (win->pdfFloatingToolBox->hasSelection()) {
                                     win->pdfFloatingToolBox->userCancelSelection();
                                 } else if (win->xournal->getSelection()) {
                                     win->xournal->clearSelection();
                                 }
                                 win->focusCanvas();
                                 return true;
                             }
                             if (xoj::keys::handleBareKey(win->control, keyval, state, true, keycode)) {
                                 win->focusCanvas();
                                 return true;
                             }
                             return false;
                         }),
                         this);
        gtk_widget_add_controller(GTK_WIDGET(this->window), keys);
    }
    g_signal_connect(get("floatingPalette"), "notify::visible", G_CALLBACK(+[](GObject*, GParamSpec*, gpointer self) {
                         auto* win = static_cast<MainWindow*>(self);
                         if (!win->firstFramePainted) {
                             // At once: the breakpoint of a narrow window hides it in the first layout
                             win->updateCanvasInset();
                         } else {
                             // Later: a reload of the toolbars hides and shows it, and the canvas must not move for
                             // that
                             win->execInUiThreadSafe([win]() { win->updateCanvasInset(); });
                         }
                     }),
                     this);
    g_signal_connect(get("tbLeft1"), "notify::visible", G_CALLBACK(+[](GObject*, GParamSpec*, gpointer self) {
                         static_cast<MainWindow*>(self)->updateFloatingPaletteVisibility();
                     }),
                     this);
    if (auto* bp = ADW_BREAKPOINT(gtk_builder_get_object(getBuilder(), "compactPaletteBreakpoint"))) {
        g_signal_connect(bp, "apply", G_CALLBACK(+[](AdwBreakpoint*, gpointer self) {
                             auto* win = static_cast<MainWindow*>(self);
                             win->compactPalette = true;
                             win->updateFloatingPaletteVisibility();
                         }),
                         this);
        g_signal_connect(bp, "unapply", G_CALLBACK(+[](AdwBreakpoint*, gpointer self) {
                             auto* win = static_cast<MainWindow*>(self);
                             win->compactPalette = false;
                             win->updateFloatingPaletteVisibility();
                         }),
                         this);
    }
    updateFloatingPaletteVisibility();

    setSidebarVisible(control->getSettings()->isSidebarVisible());

    g_signal_connect(this->splitView, "notify::show-sidebar", G_CALLBACK(+[](GObject*, GParamSpec*, gpointer self) {
                         static_cast<MainWindow*>(self)->onSidebarShownChanged();
                     }),
                     this);
    onSidebarShownChanged();

    // Window handler
    g_signal_connect(this->window, "close-request", G_CALLBACK(closeRequestCallback), this->control);
    g_signal_connect(this->window, "notify::maximized", xoj::util::wrap_for_g_callback_v<windowMaximizedCallback>,
                     this);

    // Monitor change detection via GdkSurface::enter-monitor
    g_signal_connect(this->window, "realize", G_CALLBACK(+[](GtkWidget* widget, gpointer self) {
                         auto* win = static_cast<MainWindow*>(self);
                         win->disconnectSurfaceMonitor();
                         GdkSurface* surface = gtk_native_get_surface(GTK_NATIVE(widget));
                         if (!surface) {
                             return;
                         }
                         win->monitoredSurface = surface;
                         GdkDisplay* display = gdk_surface_get_display(surface);
                         GdkMonitor* monitor = display ? gdk_display_get_monitor_at_surface(display, surface) : nullptr;
                         // The page size depends on the screen DPI, and on Wayland the monitor (hence the DPI) is only
                         // known once the compositor reports it, after the first frame. Keep the canvas hidden until
                         // then, so the page appears once at its final size instead of jumping from a guessed size.
                         if (win->getControl()->getSettings()->getDisplayDpi() != -1) {
                             win->setDPI();  // a calibrated DPI does not depend on the monitor
                             win->revealCanvas();
                         } else if (!monitor) {
                             win->hideCanvasUntilDpiKnown();
                         }
                         win->onMonitorChanged(monitor);
                         win->enterMonitorHandlerId = g_signal_connect(
                                 surface, "enter-monitor", G_CALLBACK(+[](GdkSurface*, GdkMonitor* m, gpointer data) {
                                     static_cast<MainWindow*>(data)->onMonitorChanged(m);
                                 }),
                                 win);
                     }),
                     this);
    g_signal_connect(this->window, "unrealize", G_CALLBACK(+[](GtkWidget*, gpointer self) {
                         static_cast<MainWindow*>(self)->disconnectSurfaceMonitor();
                     }),
                     this);

    updateScrollbarSidebarPosition();

    gtk_window_set_default_size(GTK_WINDOW(this->window), control->getSettings()->getMainWndWidth(),
                                control->getSettings()->getMainWndHeight());

    if (control->getSettings()->isMainWndMaximized()) {
        gtk_window_maximize(GTK_WINDOW(this->window));
    } else {
        gtk_window_unmaximize(GTK_WINDOW(this->window));
    }

    // Drag and Drop (external files, textures, or text)
    GtkDropTarget* dropTarget = gtk_drop_target_new(G_TYPE_INVALID, GDK_ACTION_COPY);
    GType dropTypes[] = {GDK_TYPE_FILE_LIST, GDK_TYPE_TEXTURE, G_TYPE_STRING};
    gtk_drop_target_set_gtypes(dropTarget, dropTypes, G_N_ELEMENTS(dropTypes));
    g_signal_connect(dropTarget, "accept", G_CALLBACK(dropAcceptCallback), this);
    g_signal_connect(dropTarget, "drop", G_CALLBACK(dropReceivedCallback), this);
    gtk_widget_add_controller(this->window, GTK_EVENT_CONTROLLER(dropTarget));

    AdwStyleManager* styleManager = adw_style_manager_get_default();
    g_signal_connect(styleManager, "notify::dark", G_CALLBACK(themeCallback), this);
    g_signal_connect(styleManager, "notify::color-scheme", G_CALLBACK(themeCallback), this);
    g_signal_connect(styleManager, "notify::high-contrast", G_CALLBACK(themeCallback), this);
#if ADW_CHECK_VERSION(1, 6, 0)
    if (adw_get_minor_version() >= 6) {  // the property only exists in libadwaita >= 1.6 at run time
        g_signal_connect(styleManager, "notify::accent-color", G_CALLBACK(themeCallback), this);
    }
#endif

    updateColorscheme();
}

void MainWindow::populate(GladeSearchpath* gladeSearchPath) {
    toolbar->populate(gladeSearchPath);
    menubar->populate(gladeSearchPath, this);

    if (auto* model = menubar->getModel()) {
        // Nested (cascading) like a menubar: each submenu sizes to its own content and Right/Left walk the tree.
        // The popover has widgets for every command, so it is built when it is opened first
        gtk_menu_button_set_create_popup_func(
                GTK_MENU_BUTTON(get("primaryMenuButton")),
                +[](GtkMenuButton* button, gpointer model) {
                    if (!gtk_menu_button_get_popover(button)) {
                        gtk_menu_button_set_popover(button, gtk_popover_menu_new_from_model_full(
                                                                    G_MENU_MODEL(model), GTK_POPOVER_MENU_NESTED));
                    }
                },
                g_object_ref(model), g_object_unref);
        // The menu displays the model's accelerators. GTK4 needs them registered on the application.
        registerMenuAccelerators(gtk_window_get_application(GTK_WINDOW(this->window)), model);
    }

    createToolbar();
    this->toolbar->setItemsChangedCallback([this]() { scheduleToolbarReload(); });

    setToolbarVisible(control->getSettings()->isToolbarVisible());
    // Now and not only when idle: else the first frame fits the page as if the palette took no room, and it jumps after
    updateCanvasInset();

    this->settingsSubscription =
            control->getSettings()->onChange(SettingsGroup::ScrollWindow | SettingsGroup::Theme | SettingsGroup::Dpi |
                                                     SettingsGroup::Toolbar | SettingsGroup::Input,
                                             [this](SettingsGroup changed) { onSettingsChanged(changed); });
}

void MainWindow::onSettingsChanged(SettingsGroup changed) {
    // A dialog applies its settings also when it goes away together with this window
    if (!this->window || gtk_widget_in_destruction(this->window)) {
        return;
    }
    if (intersects(changed, SettingsGroup::ScrollWindow)) {
        updateScrollbarSidebarPosition();
    }
    if (intersects(changed, SettingsGroup::Theme)) {
        updateColorscheme();
    }
    if (intersects(changed, SettingsGroup::Dpi)) {
        setDPI();
    }
    if (intersects(changed, SettingsGroup::Input)) {
        setGtkTouchscreenScrollingForDeviceMapping();
    }
    if (intersects(changed, SettingsGroup::Toolbar)) {
        control->loadPaletteFromSettings();
        this->toolbar->updateColorToolItems(control->getPalette());
        const RecolorParameters& recolor = control->getSettings()->getRecolorParameters();
        this->toolbar->updateColorToolItemsRecoloring(recolor.recolorizeMainView ? std::make_optional(recolor.recolor) :
                                                                                   std::nullopt);
        reloadToolbars();
    }
}

auto MainWindow::getStyleBar() const -> xoj::stylebar::StyleBar* { return styleBar.get(); }

GMenuModel* MainWindow::getMenuModel() const { return menubar->getModel(); }

void MainWindow::execInUiThreadSafe(std::function<void()> callback) { aliveFlag.post(std::move(callback)); }

MainWindow::~MainWindow() {
    // Expire pending UI-thread callbacks and detach handlers that carry `this`: the GtkWindow itself is only
    // destroyed later, in ~GladeGui, and its signals must not reach this object any more.
    aliveFlag.invalidate();
    // Nobody is told of changes once the window is gone
    control->getEvents().close();
    settingsSubscription.reset();
    for (auto& cancellable: activeDropCancellables) {
        if (cancellable) {
            g_cancellable_cancel(cancellable.get());
        }
    }
    activeDropCancellables.clear();
    if (cssProvider) {
        if (GdkDisplay* display = gdk_display_get_default()) {
            gtk_style_context_remove_provider_for_display(display, GTK_STYLE_PROVIDER(cssProvider.get()));
            if (darkCssActive && darkCssProvider) {
                gtk_style_context_remove_provider_for_display(display, GTK_STYLE_PROVIDER(darkCssProvider.get()));
            }
            if (highContrastCssActive && highContrastCssProvider) {
                gtk_style_context_remove_provider_for_display(display,
                                                              GTK_STYLE_PROVIDER(highContrastCssProvider.get()));
            }
        }
        cssProvider.reset();
        darkCssProvider.reset();
        highContrastCssProvider.reset();
        darkCssActive = highContrastCssActive = false;
    }
    if (this->window) {
        g_signal_handlers_disconnect_by_data(this->window, this);
        g_signal_handlers_disconnect_by_data(this->window, this->control);
        if (this->splitView) {
            g_signal_handlers_disconnect_by_data(this->splitView, this);
        }
        if (GtkWidget* palette = GTK_WIDGET(gtk_builder_get_object(getBuilder(), "floatingPalette"))) {
            g_signal_handlers_disconnect_by_data(palette, this);
        }
        if (GtkWidget* tbLeft1 = GTK_WIDGET(gtk_builder_get_object(getBuilder(), "tbLeft1"))) {
            g_signal_handlers_disconnect_by_data(tbLeft1, this);
        }
        if (GObject* bp = gtk_builder_get_object(getBuilder(), "compactPaletteBreakpoint")) {
            g_signal_handlers_disconnect_by_data(bp, this);
        }
    }
    if (this->revealCanvasTimeoutId != 0) {
        g_source_remove(this->revealCanvasTimeoutId);
    }
    if (this->anchoredMainMenu) {
        gtk_widget_unparent(this->anchoredMainMenu);
        this->anchoredMainMenu = nullptr;
    }
    control->detachWindow();
    if (GdkFrameClock* clock = this->window ? gtk_widget_get_frame_clock(this->window) : nullptr) {
        g_signal_handlers_disconnect_by_data(clock, this);
    }
    disconnectSurfaceMonitor();
    // AdwStyleManager outlives a window; its callbacks must not retain a dead window.
    g_signal_handlers_disconnect_by_data(adw_style_manager_get_default(), this);
}

void MainWindow::disconnectSurfaceMonitor() {
    if (this->monitoredSurface && this->enterMonitorHandlerId != 0) {
        g_signal_handler_disconnect(this->monitoredSurface, this->enterMonitorHandlerId);
    }
    this->monitoredSurface = nullptr;
    this->enterMonitorHandlerId = 0;
}

void MainWindow::onMonitorChanged(GdkMonitor* monitor) {
    if (monitor && monitor != this->lastMonitor) {
        this->lastMonitor = monitor;
        const char* monitorName = gdk_monitor_get_model(monitor);
        g_debug("Window moved to monitor \"%s\"", monitorName ? monitorName : "unknown");
        this->setDPI();
    }
    if (monitor) {
        revealCanvas();
    }
}

void MainWindow::hideCanvasUntilDpiKnown() {
    if (this->revealCanvasTimeoutId != 0 || !this->winXournal) {
        return;
    }
    gtk_widget_set_opacity(this->winXournal, 0.0);
    // Fallback for platforms that never report the monitor: show the canvas with the default DPI
    this->revealCanvasTimeoutId = g_timeout_add(
            400,
            +[](gpointer data) -> gboolean {
                auto* self = static_cast<MainWindow*>(data);
                self->revealCanvasTimeoutId = 0;
                self->revealCanvas();
                return G_SOURCE_REMOVE;
            },
            this);
}

void MainWindow::revealCanvas() {
    if (this->revealCanvasTimeoutId != 0) {
        g_source_remove(this->revealCanvasTimeoutId);
        this->revealCanvasTimeoutId = 0;
    }
    if (this->winXournal) {
        gtk_widget_set_opacity(this->winXournal, 1.0);
    }
}

void MainWindow::followSystemThemePreset() {
    Settings* settings = control->getSettings();
    if (!settings->isThemePresetFollowSystem() || settings->getThemeVariant() != THEME_VARIANT_USE_SYSTEM) {
        return;
    }
    const std::string wanted = adw_style_manager_get_dark(adw_style_manager_get_default()) ?
                                       settings->getThemePresetForDarkStyle() :
                                       settings->getThemePresetForLightStyle();
    if (settings->getThemePresetName() == wanted) {
        return;
    }
    if (auto preset = ThemePresets::findPreset(wanted)) {
        // Keep following the system: do not force a variant
        control->applyThemePreset(*preset, false);
    }
}

void MainWindow::refreshCanvasColors() { control->refreshCanvasColors(); }

void MainWindow::updateColorscheme() {
    AdwStyleManager* styleManager = adw_style_manager_get_default();
    g_signal_handlers_block_by_func(styleManager, reinterpret_cast<gpointer>(G_CALLBACK(themeCallback)), this);

    auto variant = control->getSettings()->getThemeVariant();
    switch (variant) {
        case THEME_VARIANT_FORCE_LIGHT:
            adw_style_manager_set_color_scheme(styleManager, ADW_COLOR_SCHEME_FORCE_LIGHT);
            break;
        case THEME_VARIANT_FORCE_DARK:
            adw_style_manager_set_color_scheme(styleManager, ADW_COLOR_SCHEME_FORCE_DARK);
            break;
        case THEME_VARIANT_USE_SYSTEM:
        default:
            adw_style_manager_set_color_scheme(styleManager, ADW_COLOR_SCHEME_DEFAULT);
            break;
    }

    this->darkMode = adw_style_manager_get_dark(styleManager);

    // Set up icon theme search paths (highest priority first)
    {
        const auto uiPath = this->getGladeSearchPath()->getFirstSearchPath();
        const auto lightColorIcons = (uiPath / "iconsColor-light");
        const auto darkColorIcons = (uiPath / "iconsColor-dark");
        const auto lightLucideIcons = (uiPath / "iconsLucide-light");
        const auto darkLucideIcons = (uiPath / "iconsLucide-dark");

        // icon load order from lowest priority to highest priority
        std::vector<fs::path> iconLoadOrder = {};
        const auto chosenTheme = control->getSettings()->getIconTheme();
        switch (chosenTheme) {
            case ICON_THEME_COLOR:
                iconLoadOrder = {darkLucideIcons, lightLucideIcons, darkColorIcons, lightColorIcons};
                break;
            case ICON_THEME_LUCIDE:
                iconLoadOrder = {darkColorIcons, lightColorIcons, darkLucideIcons, lightLucideIcons};
                break;
            default:
                g_message("Unknown icon theme!");
        }

        if (this->darkMode) {
            for (size_t i = 0; 2 * i + 1 < iconLoadOrder.size(); ++i) {
                std::swap(iconLoadOrder[2 * i], iconLoadOrder[2 * i + 1]);
            }
        }

        GtkIconTheme* iconTheme = gtk_icon_theme_get_for_display(gdk_display_get_default());
        std::vector<std::string> ownedPaths;
        ownedPaths.reserve(iconLoadOrder.size() + 8);

        // Highest priority paths go first in GTK4's search path array
        for (auto it = iconLoadOrder.rbegin(); it != iconLoadOrder.rend(); ++it) {
            ownedPaths.emplace_back(char_cast(it->u8string()));
        }

        char** existingPaths = gtk_icon_theme_get_search_path(iconTheme);
        if (existingPaths) {
            for (char** p = existingPaths; *p != nullptr; ++p) {
                std::string candidate(*p);
                if (std::find(ownedPaths.begin(), ownedPaths.end(), candidate) == ownedPaths.end()) {
                    ownedPaths.emplace_back(std::move(candidate));
                }
            }
            g_strfreev(existingPaths);
        }

        std::vector<const char*> cPaths;
        cPaths.reserve(ownedPaths.size() + 1);
        for (const auto& s: ownedPaths) {
            cPaths.push_back(s.c_str());
        }
        cPaths.push_back(nullptr);
        gtk_icon_theme_set_search_path(iconTheme, cPaths.data());
    }

    updateConditionalCss();

    g_debug("Theme variant: %s", this->darkMode ? "dark" : "light");
    g_debug("Icon theme: %s", iconThemeToString(control->getSettings()->getIconTheme()));

    g_signal_handlers_unblock_by_func(styleManager, reinterpret_cast<gpointer>(G_CALLBACK(themeCallback)), this);
}

void MainWindow::initXournalWidget() {
    winXournal = gtk_scrolled_window_new();
    gtk_widget_set_hexpand(winXournal, true);
    gtk_widget_set_vexpand(winXournal, true);

    setGtkTouchscreenScrollingForDeviceMapping();

    gtk_box_append(GTK_BOX(get("boxContents")), winXournal);

    scrollHandling = std::make_unique<ScrollHandling>(GTK_SCROLLED_WINDOW(winXournal));

    this->xournal = std::make_unique<XournalView>(GTK_SCROLLED_WINDOW(winXournal), control, scrollHandling.get());

    control->getZoomControl()->initZoomHandler(this->window, winXournal, xournal.get(), control);
}

void MainWindow::setGtkTouchscreenScrollingForDeviceMapping() {
    InputDeviceClass touchscreenClass =
            DeviceListHelper::getSourceMapping(GDK_SOURCE_TOUCHSCREEN, this->getControl()->getSettings());

    setGtkTouchscreenScrollingEnabled(touchscreenClass == INPUT_DEVICE_TOUCHSCREEN &&
                                      !control->getSettings()->getTouchDrawingEnabled());
}

void MainWindow::setGtkTouchscreenScrollingEnabled(bool enabled) {
    if (!control->getSettings()->getGtkTouchInertialScrollingEnabled()) {
        enabled = false;
    }
    gtk_scrolled_window_set_kinetic_scrolling(GTK_SCROLLED_WINDOW(winXournal), enabled);
}

auto MainWindow::getLayout() const -> Layout* { return this->xournal->getLayout(); }

auto MainWindow::dropAcceptCallback(GtkDropTarget* /*target*/, GdkDrop* drop, MainWindow* /*win*/) -> gboolean {
    return gdk_drop_get_drag(drop) == nullptr;
}

auto MainWindow::dropReceivedCallback(GtkDropTarget* /*target*/, const GValue* value, double /*x*/, double /*y*/,
                                      MainWindow* win) -> gboolean {
    if (const auto why = whyNothingCanBeDropped(*win->control); !why.empty()) {
        xoj::gui::showLongToast(win->toastOverlay, why, xoj::gui::REFUSAL_SECONDS);
        return FALSE;
    }

    if (G_VALUE_HOLDS(value, GDK_TYPE_FILE_LIST)) {
        // Prune already-completed/cancelled drop cancellables to avoid unbounded growth
        std::erase_if(win->activeDropCancellables,
                      [](const auto& c) { return !c || g_cancellable_is_cancelled(c.get()); });

        auto* fileList = static_cast<GdkFileList*>(g_value_get_boxed(value));
        GSList* files = fileList ? gdk_file_list_get_files(fileList) : nullptr;
        std::vector<GFile*> validFiles;
        for (GSList* l = files; l != nullptr; l = l->next) {
            if (GFile* file = G_FILE(l->data)) {
                validFiles.push_back(file);
            }
        }
        if (validFiles.empty()) {
            g_slist_free(files);
            return FALSE;
        }

        DocumentOpener& opener = win->control->getDocumentOpener();
        std::optional<fs::path> unknown;
        if (validFiles.size() == 1) {
            // Without a path, it can only be a picture
            const fs::path file = Util::fromGFile(validFiles.front());
            if (opener.isOpenedByADrop(file)) {
                g_slist_free(files);
                // Later: the program where the file comes from waits for the end of the drop
                win->execInUiThreadSafe([&opener, file] { opener.openFile(file); });
                return TRUE;
            }
            if (opener.hasUnknownExtension(file) && !hasNameOfAPicture(file)) {
                unknown = file;
            }
        }
        const size_t skippedNotebooks = std::erase_if(
                validFiles, [&opener](GFile* file) { return opener.isOpenedByADrop(Util::fromGFile(file)); });

        const size_t toProcess = std::min(validFiles.size(), MAX_DROPPED_FILES);
        const size_t skippedTooMany = validFiles.size() - toProcess;
        auto batch = std::make_shared<DropBatchState>(win, win->aliveFlag.token(), toProcess, skippedTooMany);
        batch->skippedNotebooks = skippedNotebooks;
        batch->unknown = std::move(unknown);
        if (toProcess == 0) {
            finishDrop(batch);
        }

        for (size_t i = 0; i < toProcess; ++i) {
            GFile* file = validFiles[i];
            xoj::util::GObjectSPtr<GCancellable> cancel(g_cancellable_new(), xoj::util::adopt);
            win->activeDropCancellables.push_back(cancel);

            auto* state = new DropFileAsyncState(batch, i, cancel);
            state->timeoutId = g_timeout_add(
                    10000,
                    +[](gpointer data) -> gboolean {
                        auto* st = static_cast<DropFileAsyncState*>(data);
                        st->timeoutId.consume();
                        st->timedOut = true;
                        g_cancellable_cancel(st->cancellable.get());
                        g_warning("Timeout... Cancel loading URL");
                        return G_SOURCE_REMOVE;
                    },
                    state);

            g_file_read_async(file, G_PRIORITY_DEFAULT, cancel.get(), onDropFileReadReady, state);
        }
        g_slist_free(files);
        return TRUE;
    }

    if (G_VALUE_HOLDS(value, GDK_TYPE_TEXTURE)) {
        auto* texture = GDK_TEXTURE(g_value_get_object(value));
        if (GBytes* pngBytes = texture ? gdk_texture_save_to_png_bytes(texture) : nullptr) {
            gsize len = 0;
            const void* raw = g_bytes_get_data(pngBytes, &len);
            if (raw && len > 0) {
                win->control->getClipboardController().clipboardPasteImageData(
                        std::string(static_cast<const char*>(raw), len));
                g_bytes_unref(pngBytes);
                return TRUE;
            }
            g_bytes_unref(pngBytes);
        }
        return FALSE;
    }

    if (G_VALUE_HOLDS(value, G_TYPE_STRING)) {
        const char* text = g_value_get_string(value);
        if (text) {
            win->control->getClipboardController().clipboardPasteText(text);
            return TRUE;
        }
        return FALSE;
    }

    return FALSE;
}

auto MainWindow::getControl() const -> Control* { return control; }

void MainWindow::updateScrollbarSidebarPosition() {
    // Part 1: update scrollbar position
    if (winXournal != nullptr) {
        GtkScrolledWindow* scrolledWindow = GTK_SCROLLED_WINDOW(winXournal);

        ScrollbarHideType type = this->getControl()->getSettings()->getScrollbarHideType();

        bool scrollbarOnLeft = control->getSettings()->isScrollbarOnLeft();
        if (scrollbarOnLeft) {
            gtk_scrolled_window_set_placement(scrolledWindow, GTK_CORNER_TOP_RIGHT);
        } else {
            gtk_scrolled_window_set_placement(scrolledWindow, GTK_CORNER_TOP_LEFT);
        }

        gtk_widget_set_visible(gtk_scrolled_window_get_hscrollbar(scrolledWindow), !(type & SCROLLBAR_HIDE_HORIZONTAL));
        gtk_widget_set_visible(gtk_scrolled_window_get_vscrollbar(scrolledWindow), !(type & SCROLLBAR_HIDE_VERTICAL));

        gtk_scrolled_window_set_overlay_scrolling(scrolledWindow,
                                                  !control->getSettings()->isScrollbarFadeoutDisabled());
    }

    // Part 2: update sidebar position & width
    this->sidebarResizer->applySettings();
}

auto MainWindow::closeRequestCallback(GtkWindow* /*window*/, Control* control) -> gboolean {
    control->quit();
    return TRUE;
}

void MainWindow::setSidebarVisible(bool visible) {
    if (this->splitView != nullptr) {
        adw_overlay_split_view_set_show_sidebar(this->splitView, visible);
    }
}

auto MainWindow::isSidebarShown() const -> bool {
    return this->splitView != nullptr && adw_overlay_split_view_get_show_sidebar(this->splitView);
}

void MainWindow::onSidebarShownChanged() {
    if (this->splitView == nullptr) {
        return;
    }
    const bool shown = isSidebarShown();
    GtkWidget* sidebarWidget = adw_overlay_split_view_get_sidebar(this->splitView);
    // Before libadwaita 1.6 a hidden sidebar can otherwise keep and get the keyboard
    GtkWidget* focus = gtk_root_get_focus(GTK_ROOT(this->window));
    if (!shown && focus && gtk_widget_is_ancestor(focus, sidebarWidget)) {
        focusCanvas();
    }
    gtk_widget_set_can_focus(sidebarWidget, shown);
    if (Sidebar* sidebar = this->control->getSidebar()) {
        sidebar->shownChanged();
    }
    // Escape or a swipe hides an overlaid sidebar without the command
    if (auto* actions = this->control->getActionDatabase()) {
        actions->setActionState(Action::SHOW_SIDEBAR, shown);
    }
    this->control->getPageController().updatePageActions();
}

void MainWindow::setToolbarVisible(bool visible) {
    Settings* settings = control->getSettings();

    settings->setToolbarVisible(visible);
    if (headerBar) {
        gtk_widget_set_visible(GTK_WIDGET(headerBar), visible);
    }
    if (styleBar) {
        styleBar->setAllowed(visible);
    }
    for (auto& w: this->toolbarWidgets) {
        if (!visible || (gtk_widget_get_first_child(w.get()) != nullptr)) {
            gtk_widget_set_visible(w.get(), visible);
        }
    }
}

void MainWindow::initHeaderBar() {
    headerBar = ADW_HEADER_BAR(get("headerBar"));
    statusFile = GTK_LABEL(get("statusFile"));

    // Respect the compositor's decoration preference. GTK decides at realize time: with server-side
    // decorations (niri/sway with "prefer no CSD", most X11 WMs) the header bar stays a plain in-window bar
    // without window buttons. When GTK chose client-side decorations it marks the window ".csd"; then the
    // header bar becomes the only title bar, the way AdwApplicationWindow does it.
    adw_header_bar_set_show_start_title_buttons(headerBar, false);
    adw_header_bar_set_show_end_title_buttons(headerBar, false);
    g_signal_connect(this->window, "realize", G_CALLBACK(+[](GtkWidget* w, gpointer self) {
                         if (!gtk_widget_has_css_class(w, "csd") || gtk_window_get_titlebar(GTK_WINDOW(w))) {
                             return;
                         }
                         auto* win = static_cast<MainWindow*>(self);
                         win->execInUiThreadSafe([w, win]() {
                             GtkWidget* placeholder = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
                             gtk_widget_set_visible(placeholder, false);
                             gtk_window_set_titlebar(GTK_WINDOW(w), placeholder);
                             adw_header_bar_set_show_start_title_buttons(win->headerBar, true);
                             adw_header_bar_set_show_end_title_buttons(win->headerBar, true);
                         });
                     }),
                     this);

    auto model = [this]() { return this->menubar->getModel(); };
    auto refocus = [this]() { this->focusCanvas(); };
    commandPalette = std::make_unique<CommandPalette>(GTK_WINDOW(this->window), popoverAnchor, model, refocus);
    shortcutSheet = std::make_unique<ShortcutSheet>(GTK_WINDOW(this->window), popoverAnchor, model, refocus);
}

void MainWindow::focusCanvasAfterLoad() {
    execInUiThreadSafe([this]() {
        if (!this->xournal || control->getTextEditor() || (commandPalette && commandPalette->isOpen())) {
            return;
        }
        GtkWidget* focus = gtk_window_get_focus(GTK_WINDOW(this->window));
        if (focus && (GTK_IS_EDITABLE(focus) || GTK_IS_TEXT_VIEW(focus))) {
            return;
        }
        focusCanvas();
    });
}

bool MainWindow::focusIsOnToolChrome() {
    GtkWidget* focus = gtk_window_get_focus(GTK_WINDOW(this->window));
    if (!focus) {
        // Nothing has the keyboard (e.g. the widget that had it was hidden): the keys are meant for the canvas, and
        // no widget took them
        return true;
    }
    if ((this->xournal && focus == this->xournal->getWidget()) || GTK_IS_EDITABLE(focus) || GTK_IS_TEXT_VIEW(focus)) {
        return false;
    }
    auto inside = [focus](GtkWidget* area) { return area && (focus == area || gtk_widget_is_ancestor(focus, area)); };
    return inside(GTK_WIDGET(headerBar)) || inside(get("floatingPalette")) || inside(get("styleBarRevealer")) ||
           inside(get("pdfFloatingToolbox"));
}

void MainWindow::focusCanvas() {
    if (this->xournal) {
        gtk_widget_grab_focus(this->xournal->getWidget());
    }
}

void MainWindow::openCommandPalette() { commandPalette->open(); }

void MainWindow::openShortcutSheet() { shortcutSheet->open(); }

void MainWindow::openMainMenu() {
    GtkWidget* button = get("primaryMenuButton");
    if (gtk_widget_get_mapped(button)) {
        gtk_menu_button_popup(GTK_MENU_BUTTON(button));
        return;
    }
    // Header bar hidden (fullscreen/presentation): show the same menu anchored to the top of the content instead.
    GMenuModel* model = menubar->getModel();
    if (!model) {
        return;
    }
    if (!anchoredMainMenu) {
        anchoredMainMenu = gtk_popover_menu_new_from_model_full(model, GTK_POPOVER_MENU_NESTED);
        gtk_popover_set_has_arrow(GTK_POPOVER(anchoredMainMenu), false);
        gtk_popover_set_position(GTK_POPOVER(anchoredMainMenu), GTK_POS_BOTTOM);
        gtk_widget_set_parent(anchoredMainMenu, popoverAnchor);
        g_signal_connect(anchoredMainMenu, "closed",
                         G_CALLBACK(+[](GtkPopover*, gpointer self) { static_cast<MainWindow*>(self)->focusCanvas(); }),
                         this);
    }
    gtk_popover_popup(GTK_POPOVER(anchoredMainMenu));
}

void MainWindow::setDocumentTitle(const std::string& title, const std::string& subtitle) {
    if (statusFile) {
        gtk_label_set_text(statusFile, title.c_str());
        gtk_widget_set_tooltip_text(GTK_WIDGET(statusFile), subtitle.empty() ? nullptr : subtitle.c_str());
    }
}

void MainWindow::updateFloatingPaletteVisibility() {
    GtkWidget* palette = get("floatingPalette");
    GtkWidget* tbLeft1 = get("tbLeft1");
    if (!palette || !tbLeft1) {
        return;
    }
    gtk_widget_set_visible(palette, !compactPalette && gtk_widget_get_visible(tbLeft1));
}

void MainWindow::updateCanvasInset() {
    GtkWidget* card = get("floatingPalette");
    if (!card || !this->xournal) {
        return;
    }
    int inset = 0;
    if (gtk_widget_get_visible(card)) {
        int natural = 0;
        gtk_widget_measure(card, GTK_ORIENTATION_HORIZONTAL, -1, nullptr, &natural, nullptr, nullptr);
        inset = natural + gtk_widget_get_margin_start(card) + 6;
    }
    if (inset != this->xournal->getLayout()->getLeftInset()) {
        this->xournal->getLayout()->setLeftInset(inset);
        control->getZoomControl()->updateZoomFitValue();
    }
}

void MainWindow::setMaximized(bool maximized) { this->maximized = maximized; }

auto MainWindow::isMaximized() const -> bool { return this->maximized; }

auto MainWindow::setFullscreen(bool enabled) const -> void {
    if (enabled) {
        gtk_window_fullscreen(GTK_WINDOW(this->getWindow()));
    } else {
        gtk_window_unfullscreen(GTK_WINDOW(this->getWindow()));
    }
}

auto MainWindow::isDarkTheme() const -> bool { return this->darkMode; }

auto MainWindow::getXournal() const -> XournalView* { return xournal.get(); }

auto MainWindow::windowMaximizedCallback(GObject* window, GParamSpec*, MainWindow* win) -> void {
    win->setMaximized(gtk_window_is_maximized(GTK_WINDOW(window)));
}

void MainWindow::toolbarSelected(const std::string& id) {
    // A selected layout that no longer exists (e.g. a removed classic one) falls back to the default layout.
    toolbarSelected(toolbar->getModel()->findOrDefault(id));
}

void MainWindow::toolbarSelected(ToolbarData* d) {
    if (!d || this->selectedToolbar == d) {
        return;
    }

    Settings* settings = control->getSettings();
    settings->setSelectedToolbar(d->getId());

    this->clearToolbar();
    this->loadToolbar(d);
}

auto MainWindow::clearToolbar() -> const ToolbarData* {
    if (this->selectedToolbar != nullptr) {
        for (size_t i = 0; i < TOOLBAR_DEFINITIONS_LEN; i++) {
            ToolMenuHandler::unloadToolbar(this->toolbarWidgets[i].get());
        }

        this->toolbar->freeDynamicToolbarItems();
    }
    return std::exchange(this->selectedToolbar, nullptr);
}

void MainWindow::loadToolbar(ToolbarData* d) {
    this->selectedToolbar = d;

    for (size_t i = 0; i < TOOLBAR_DEFINITIONS_LEN; i++) {
        this->toolbar->load(d, this->toolbarWidgets[i].get(), TOOLBAR_DEFINITIONS[i].propName,
                            TOOLBAR_DEFINITIONS[i].horizontal, TOOLBAR_DEFINITIONS[i].takesUnplacedCommands);
    }
    // The layout may differ from the saved one (fallback to the default): keep the menu's radio state in sync
    if (this->menubar->getModel()) {
        updateToolbarMenu();
    }
    updateFloatingPaletteVisibility();
    execInUiThreadSafe([this]() { updateCanvasInset(); });
}

void MainWindow::reloadToolbars() {
    ToolbarData* d = getSelectedToolbar();
    this->clearToolbar();
    this->toolbarSelected(d);
}

void MainWindow::scheduleToolbarReload() {
    if (std::exchange(this->toolbarReloadPending, true)) {
        return;
    }
    // Later: a plugin adds several buttons at once, or removes the one which was just clicked
    execInUiThreadSafe([this]() {
        this->toolbarReloadPending = false;
        reloadToolbars();
        setToolbarVisible(control->getSettings()->isToolbarVisible());
    });
}

auto MainWindow::getSelectedToolbar() const -> ToolbarData* { return this->selectedToolbar; }

void MainWindow::setDynamicallyGeneratedSubmenuDisabled(bool disabled) { menubar->setDisabled(disabled); }

void MainWindow::updateToolbarMenu() {
    menubar->getToolbarSelectionSubmenu().update(toolbar.get(), this->selectedToolbar);
}

void MainWindow::createToolbar() {
    toolbarSelected(control->getSettings()->getSelectedToolbar());

    this->control->getScheduler()->unblockRerenderZoom();
}

void MainWindow::updatePageNumbers(size_t page, size_t pagecount, size_t pdfpage) {
    toolbar->setPageInfo(page, pagecount, pdfpage);
}

auto MainWindow::getMenubar() const -> Menubar* { return menubar.get(); }

auto MainWindow::getToastOverlay() const -> AdwToastOverlay* { return toastOverlay; }

void MainWindow::show(GtkWindow* /*parent*/) {
    gtk_window_present(GTK_WINDOW(this->window));
    control->windowShown();
    if (GdkFrameClock* clock = gtk_widget_get_frame_clock(this->window)) {
        g_signal_connect(clock, "after-paint", G_CALLBACK(+[](GdkFrameClock* clock, gpointer self) {
                             g_signal_handlers_disconnect_matched(clock, G_SIGNAL_MATCH_DATA, 0, 0, nullptr, nullptr,
                                                                  self);
                             static_cast<MainWindow*>(self)->onFirstFrame();
                         }),
                         this);
    }
}

void MainWindow::onFirstFrame() {
    this->firstFramePainted = true;
#ifdef ENABLE_AUDIO
    // Not before: looking for the sound devices takes long
    if (auto* audio = control->getAudioController()) {
        audio->lookForDevices();
    }
#endif
}

void MainWindow::removeAudioControls() {
    menubar->removeAudioItems();
    ToolbarData* shown = getSelectedToolbar();
    clearToolbar();
    toolbar->removeAudioItems();
    toolbarSelected(shown);
}

void MainWindow::setUndoDescription(const string& description) { menubar->setUndoDescription(description); }

void MainWindow::setRedoDescription(const string& description) { menubar->setRedoDescription(description); }

auto MainWindow::getToolbarModel() const -> ToolbarModel* { return this->toolbar->getModel(); }

auto MainWindow::getToolMenuHandler() const -> ToolMenuHandler* { return this->toolbar.get(); }

void MainWindow::loadMainCSS(GladeSearchpath* gladeSearchPath, const gchar* cssFilename) {
    auto filepath = gladeSearchPath->findFile("", cssFilename);
    cssProvider.reset(gtk_css_provider_new(), xoj::util::adopt);
    gtk_css_provider_load_from_path(cssProvider.get(), char_cast(filepath.u8string().c_str()));
    if (GdkDisplay* display = gdk_display_get_default()) {
        gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(cssProvider.get()),
                                                   GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    }

    // Colour-scheme specific overrides. CSS @media queries would need GTK >= 4.20, so these are separate
    // stylesheets toggled by updateConditionalCss().
    auto loadOptional = [&](const char* name) -> xoj::util::GObjectSPtr<GtkCssProvider> {
        auto path = gladeSearchPath->findFile("", name);
        if (path.empty() || !fs::exists(path)) {
            return {};
        }
        xoj::util::GObjectSPtr<GtkCssProvider> provider(gtk_css_provider_new(), xoj::util::adopt);
        gtk_css_provider_load_from_path(provider.get(), char_cast(path.u8string().c_str()));
        return provider;
    };
    darkCssProvider = loadOptional("xournalpp-dark.css");
    highContrastCssProvider = loadOptional("xournalpp-hc.css");
}

void MainWindow::updateConditionalCss() {
    GdkDisplay* display = gdk_display_get_default();
    if (!display) {
        return;
    }
    AdwStyleManager* styleManager = adw_style_manager_get_default();
    auto sync = [display](GtkCssProvider* provider, bool wanted, bool& active) {
        if (!provider || wanted == active) {
            return;
        }
        if (wanted) {
            // One above the main stylesheet so these rules win over it.
            gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(provider),
                                                       GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
        } else {
            gtk_style_context_remove_provider_for_display(display, GTK_STYLE_PROVIDER(provider));
        }
        active = wanted;
    };
    sync(darkCssProvider.get(), adw_style_manager_get_dark(styleManager), darkCssActive);
    sync(highContrastCssProvider.get(), adw_style_manager_get_high_contrast(styleManager), highContrastCssActive);
}

PdfFloatingToolbox* MainWindow::getPdfToolbox() const { return this->pdfFloatingToolBox.get(); }

void MainWindow::setDPI() const {
    if (auto dpi = this->getControl()->getSettings()->getDisplayDpi(); dpi == -1) {
        auto res = xoj::util::gtk::getWidgetDPI(this->window);
        this->getControl()->getZoomControl()->setZoom100Value(res.value_or(Util::DPI_NORMALIZATION_FACTOR) /
                                                              Util::DPI_NORMALIZATION_FACTOR);
    } else {
        this->getControl()->getZoomControl()->setZoom100Value(dpi / Util::DPI_NORMALIZATION_FACTOR);
    }
}
