#pragma once

#include <cstdint>  // for uint8_t
#include <memory>   // for unique_ptr
#include <utility>  // for pair
#include <vector>   // for vector

#include <gdk/gdk.h>  // for GdkRectangle
#include <glib.h>     // for gboolean
#include <gtk/gtk.h>  // for GtkButton, GtkOverlay

#include "model/LinkTarget.h"       // for LinkTargetPtr
#include "model/PageRef.h"          // for PageRef
#include "pdf/base/XojPdfPage.h"    // for XojPdfPageSelectionStyle
#include "util/Color.h"             // for Color
#include "util/raii/AliveFlag.h"    // for AliveFlag
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr

class MainWindow;
class PdfElemSelection;

enum class PdfMarkerStyle : uint8_t {
    POS_TEXT_BOTTOM = 0,
    POS_TEXT_MIDDLE,
    POS_TEXT_TOP,

    WIDTH_TEXT_LINE,
    WIDTH_TEXT_HEIGHT
};


class PdfFloatingToolbox {
public:
    PdfFloatingToolbox(MainWindow* theMainWindow, GtkOverlay* overlay);
    PdfFloatingToolbox& operator=(const PdfFloatingToolbox&) = delete;
    PdfFloatingToolbox(const PdfFloatingToolbox&) = delete;
    PdfFloatingToolbox& operator=(PdfFloatingToolbox&&) = delete;
    PdfFloatingToolbox(PdfFloatingToolbox&&) = delete;
    ~PdfFloatingToolbox();

public:
    /// Show the toolbox at the provided coordinates (in widget-coordinates).
    /// Must have an active selection.
    void show(int x, int y);

    /// Hide the floating toolbox widget (keeping the current selection).
    void hide();

    /// Show a color control for an existing highlight selected with Smart Select.
    void showForObjectSelection(int x, int y);

    /// Returns true if the toolbox is currently hidden.
    bool isHidden() const;

    /// Returns the selection, or nullptr if no PDF element is selected.
    PdfElemSelection* getSelection() const;

    /// Clears the current selection (without any visual effects).
    void clearSelection();

    /// Create a new selection (without any visual effects)
    /// Starts a selection of the text of the PDF page which `page` shows. nullptr, and no selection, if it has none
    /// which can be read
    const PdfElemSelection* newSelection(double x, double y, const PageRef& page);

    /// Returns true iff a PDF element is selected;
    bool hasSelection() const;

    /// Cancel the selection, rerender the page, and hide the toolbox. Keyboard focus stays where it is.
    void cancelSelection();
    /// cancelSelection(), then the canvas takes the keyboard (after the toolbox's own buttons and canvas gestures)
    void userCancelSelection();
    /// userCancelSelection() if there is a selection: another one starts, or a gesture took it back
    void dropSelection();

    /// Track selection style used for unfinalized selections
    XojPdfPageSelectionStyle selectionStyle = XojPdfPageSelectionStyle::Linear;

    /// Copy Selection to the Clipboard.
    void copyTextToClipboard();

    /// A highlight color was picked (a preset or the color dialog): it becomes the color of the Highlighter, and the
    /// selected text is highlighted or the selected highlight recolored with it.
    void pickHighlightColor(Color picked);
    /// A color for underline and strikethrough was picked: it becomes the color of the Text tool. Marks nothing yet.
    void pickTextColor(Color picked);

private:
    void show();
    static void highlightColorCb(GtkButton* button, PdfFloatingToolbox* pft);
    static void textColorCb(GtkButton* button, PdfFloatingToolbox* pft);
    static void highlightPresetCb(GtkButton* button, PdfFloatingToolbox* pft);
    void updateColorButtons();
    /// Opens the color dialog; `picked` runs unless it is cancelled
    void chooseColor(const char* title, Color initial, void (PdfFloatingToolbox::*picked)(Color));

    static gboolean getOverlayPosition(GtkOverlay* overlay, GtkWidget* widget, GdkRectangle* allocation,
                                       PdfFloatingToolbox* self);

    static void switchSelectTypeCb(GtkButton* button, PdfFloatingToolbox* pft);
    static void strikethroughCb(GtkButton* button, PdfFloatingToolbox* pft);
    static void underlineCb(GtkButton* button, PdfFloatingToolbox* pft);
    static void linkCb(GtkButton* button, PdfFloatingToolbox* pft);
    static void copyTextCb(GtkButton* button, PdfFloatingToolbox* pft);
    static void highlightCb(GtkButton* button, PdfFloatingToolbox* pft);

    /// Marks the selected text, as one undo step
    void createStrokes(PdfMarkerStyle position, PdfMarkerStyle width, int markerOpacity,
                       const LinkTargetPtr& link = nullptr);
    void connectSignal(gpointer instance, const char* detailedSignal, GCallback handler);

private:
    bool objectSelection = false;
    GtkWidget* floatingToolbox;
    MainWindow* theMainWindow;
    Color color;      ///< Remembered Highlighter color
    Color textColor;  ///< Remembered Text-tool color for underline/strikethrough

    /// The overlay that the toolbox should be displayed in.
    xoj::util::GObjectSPtr<GtkOverlay> overlay;

    std::unique_ptr<PdfElemSelection> pdfElemSelection;
    std::vector<std::pair<xoj::util::GObjectSPtr<GObject>, gulong>> signalConnections;

    xoj::util::GObjectSPtr<GCancellable> colorDialogCancellable;
    xoj::util::AliveFlag alive;

    struct {
        int x;
        int y;
    } position;
};
