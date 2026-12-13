/*
 * Xournal++
 *
 * The main Control
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <limits>  // for numeric_limits
#include <string>  // for string

#include <gdk-pixbuf/gdk-pixbuf.h>  // for GdkPixbuf
#include <gdk/gdk.h>                // for GdkClipboard
#include <gio/gio.h>                // for GAsyncResult, GCancellable
#include <glib.h>                   // for gulong, gpointer
#include <gtk/gtk.h>                // for GtkWidget

#include "util/raii/GObjectSPtr.h"

class ObjectInputStream;
class EditSelection;

class ClipboardListener {
public:
    virtual void clipboardCutCopyEnabled(bool enabled) = 0;
    virtual void clipboardPasteEnabled(bool enabled) = 0;
    virtual void clipboardPasteText(std::string text) = 0;
    virtual void clipboardPasteImage(GdkPixbuf* img) = 0;
    virtual void clipboardPasteImageData(std::string data) = 0;
    virtual void clipboardPasteXournal(ObjectInputStream& in) = 0;
    virtual void deleteSelection() = 0;

    virtual ~ClipboardListener();
};

class ClipboardHandler {
public:
    ClipboardHandler(ClipboardListener* listener, GtkWidget* widget);
    virtual ~ClipboardHandler();

public:
    bool paste();
    bool cut();
    bool copy();

    void setSelection(EditSelection* selection);

    void setCopyCutEnabled(bool enabled);

private:
    static void changedCallback(GdkClipboard* clip, ClipboardHandler* handler);
    void updateFormats();
    /// @return false if no readable format is available
    bool dispatchPaste(bool skipXournal = false);

    void requestUris();
    void requestImage();
    void requestUrisOrImage();
    /// Reading/parsing the application/xournal data failed: try the other formats, or report an error
    void failXournalPaste();
    void onXournalBytes(GBytes* bytes);

    struct UriPasteState;
    static void pasteNextGifFile(UriPasteState* state);

    static void pasteClipboardContents(GObject* source, GAsyncResult* res, gpointer userData);
    static void pasteClipboardGif(GObject* source, GAsyncResult* res, gpointer userData);
    static void pasteClipboardUris(GObject* source, GAsyncResult* res, gpointer userData);
    static void pasteClipboardTexture(GObject* source, GAsyncResult* res, gpointer userData);
    static void pasteClipboardText(GObject* source, GAsyncResult* res, gpointer userData);

private:
    ClipboardListener* listener = nullptr;
    GdkClipboard* clipboard = nullptr;
    gulong handlerId = std::numeric_limits<gulong>::max();
    xoj::util::GObjectSPtr<GCancellable> cancellable;

    EditSelection* selection = nullptr;

    bool containsText = false;
    bool containsXournal = false;
    bool containsImage = false;
    bool containsGif = false;
    bool containsUri = false;
};
