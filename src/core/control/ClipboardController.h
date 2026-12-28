/*
 * Xournal++
 *
 * Cut, copy and paste of everything: elements, text, pictures
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>  // for unique_ptr
#include <string>  // for string

#include <gdk-pixbuf/gdk-pixbuf.h>  // for GdkPixbuf
#include <gtk/gtk.h>                // for GtkWidget

#include "model/Element.h"  // for ElementPtr

#include "ClipboardHandler.h"  // for ClipboardListener

class ClipboardUi;
class Document;
class EditSelection;
class Image;
class ObjectInputStream;
class Settings;
class ToolHandler;
class UndoRedoHandler;

/**
 * ClipboardHandler talks to the clipboard of the display; this class says what is pasted where, as undo steps, and
 * which of the commands are enabled.
 */
class ClipboardController final: public ClipboardListener {
public:
    ClipboardController(Document& doc, UndoRedoHandler& undoRedo, Settings& settings, ToolHandler& tools,
                        ClipboardUi& ui);
    ~ClipboardController() override;

    /// Starts watching the clipboard of the display of `widget`
    void attach(GtkWidget* widget);
    void detach();

    bool cut();
    bool copy();
    bool paste();

    /// What cut and copy take. Null: nothing is selected
    void setSelection(EditSelection* selection);
    /// For what is typed, which has its own selection
    void setCopyCutEnabled(bool enabled);

    /// Puts a new picture, scaled to fit, or another element on the current page and selects it, as one undo step.
    /// A drop of several files shifts each by the offset
    void insertImage(std::unique_ptr<Image> image, double offsetX = 0.0, double offsetY = 0.0);
    void insert(ElementPtr element, double offsetX = 0.0, double offsetY = 0.0);

    // ClipboardListener
    void clipboardCutCopyEnabled(bool enabled) override;
    void clipboardPasteEnabled(bool enabled) override;
    void clipboardPasteText(std::string text) override;
    void clipboardPasteImage(GdkPixbuf* img) override;
    void clipboardPasteImageData(std::string data) override;
    void clipboardPasteXournal(ObjectInputStream& in) override;
    void deleteSelection() override;

private:
    Document& doc;
    UndoRedoHandler& undoRedo;
    Settings& settings;
    ToolHandler& toolHandler;
    ClipboardUi& ui;
    EditSelection* selection = nullptr;  ///< For the handler, which may come after it
    std::unique_ptr<ClipboardHandler> handler;
};
