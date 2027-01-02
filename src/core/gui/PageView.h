/*
 * Xournal++
 *
 * Displays a single page
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <cstdint>  // for uint64_t
#include <memory>   // for unique_ptr, shared_ptr
#include <mutex>    // for mutex
#include <optional>
#include <string>  // for string
#include <vector>  // for vector

#include <cairo.h>    // for cairo_t
#include <gdk/gdk.h>  // for GdkEventKey, GdkRGBA, GdkRectangle
#include <gtk/gtk.h>  // for GtkWidget

#include "control/ShapeToolKind.h"
#include "control/ToolEnums.h"
#include "control/interaction/PageLinks.h"  // for PageLinks, FoundLink
#include "gui/inputdevices/DeviceId.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/inputdevices/PositionInputData.h"  // for PositionInputData
#include "model/Ids.h"                // for ElementId
#include "model/LinkTarget.h"         // for LinkTargetPtr
#include "model/PageListener.h"       // for PageListener
#include "model/PageRef.h"            // for PageRef
#include "model/ShapeTypes.h"         // for ShapeId
#include "util/Range.h"               // for Range
#include "util/Rectangle.h"           // for Rectangle
#include "util/Util.h"                // for npos
#include "util/raii/CairoWrappers.h"  // for CairoSurfaceSPtr
#include "util/raii/GObjectSPtr.h"    // for GObjectSPtr
#include "view/BindHighlight.h"       // for BindHighlight
#include "view/HiddenElements.h"      // for HiddenElementsPtr
#include "view/HoverHighlight.h"      // for HoverHighlight
#include "view/LinkLook.h"            // for LinkLook
#include "view/RenderPlan.h"          // for RenderTarget
#include "view/Repaintable.h"         // for Repaintable

#include "Layout.h"            // for Layout
#include "LegacyRedrawable.h"  // for LegacyRedrawable
#include "RenderedPart.h"      // for RenderedPart, PageTextureTile

class InputHandler;
class Layer;
class SearchControl;
class Settings;
class Text;
class TextEditor;
class LinkHandler;
class XournalView;
namespace xoj::canvastool {
class CanvasTool;
}
class Element;
class Range;
class TexImage;
class XojPdfRectangle;
class XojPdfPage;
class ShapeRecognizer;
struct StraightLineConstraintState;

namespace xoj::view {
class OverlayView;
class ToolView;
}  // namespace xoj::view

class XojPageView: public LegacyRedrawable, public PageListener, public xoj::view::Repaintable {
public:
    XojPageView(XournalView* xournal, const PageRef& page);
    ~XojPageView() override;

public:
    void addOverlayView(std::unique_ptr<xoj::view::OverlayView>);
    void rerenderPage(bool sizeChanged = false) override;
    void rerenderPageForPreload(std::uint64_t generation);
    void rerenderPageForTarget(double zoom, int dpiScale);
    void rerenderRect(double x, double y, double width, double height) override;
    void clearCancelledPreload(std::uint64_t expectedGeneration);
    void clearCancelledRender();

    /// The color of links has changed: renders the page again if it has some
    void refreshLinkMarks();

    void repaintPage() const override;
    void repaintArea(double x1, double y1, double x2, double y2) const override;

    // Repaintable interface
    void flagDirtyRegion(const Range& rg) const override;
    /**
     * @brief This draws the ToolView directly onto the buffer, deletes the view and repaints the given range
     *      Used to avoid blinking when a tool finished editing an element
     */
    void drawAndDeleteToolView(xoj::view::ToolView* v, const Range& rg) override;
    /**
     * @brief Simply deletes an overlay and any trace of it on the display (provided the overlay is contained in the
     * given range)
     */
    void deleteOverlayView(xoj::view::OverlayView* v, Range rg) override;

    double getZoom() const override;
    int getDpiScaleFactor() const override;
    ZoomControl* getZoomControl() const override;
    Range getVisiblePart() const override;

    double getWidth() const override;
    double getHeight() const override;

    cairo_operator_t getHighlighterOperator() const override;
    const XojPage* getHighlightedPage() const override;
    // End of Repaintable interface

    xoj::util::Point<double> toWidgetCoordinates(const xoj::util::Point<double>& p) const override;
    xoj::util::Rectangle<double> toWidgetCoordinates(const xoj::util::Rectangle<double>& r) const override;


    void setSelected(bool selected);

    void setIsVisible(bool visible);

    bool isSelected() const;
    inline bool isVisible() const { return visible; }

    void endText();

    void endLink();

    void endSpline();

    void cancelActiveToolInput();
    /**
     * The tool is going away: its gestures (also one which is being edited, or lingers) are cancelled and dropped.
     * Nothing of them is kept, unlike what cancelActiveToolInput() does.
     */
    void dropGesturesOf(const xoj::canvastool::CanvasTool& tool);
    /// Whether the running gesture holds elements of the document (InputHandler::holdsElements)
    bool gestureHoldsElements() const;
    bool hasRunningGesture() const { return inputHandler != nullptr; }
    /// The view is about to be destroyed: takes back what a running gesture did outside of it. What the gesture holds
    /// inside the view dies with it.
    void abandonGesture();
    void resetShapeRecognizer();
    /// What the stroke gestures of this page share: the line constraint (Shift) and the shape recognizer
    StraightLineConstraintState& getStraightLineConstraint();
    ShapeRecognizer& getShapeRecognizer();
    /// The shape which was marked for binding when the running press came
    std::optional<ShapeId> getBindTargetAtPress() const { return bindTargetAtPress; }

    bool searchTextOnPage(const std::string& text, size_t index, size_t* occurrences, XojPdfRectangle* matchRect);

    /// A search looked at this page
    bool hasSearchResults() const { return this->search != nullptr; }
    /// The page was turned, resized or got another background or contents
    void forgetSearchResults();
    /// After the page changed: the boxes of a search move where the words are now
    void refreshSearchResults();

    bool onKeyPressEvent(const KeyEvent& event);
    bool onKeyReleaseEvent(const KeyEvent& event);

    bool cut();
    bool copy();
    bool paste();

    bool actionDelete();

    void deleteViewBuffer() override;
    bool tryDeleteViewBuffer();

    /**
     * Returns whether this PageView contains the
     * given point on the display
     */
    bool containsPoint(int x, int y, bool local = false) const;

    GdkRGBA getCanvasColor(CanvasRole role) override;
    /// Whether something of the page is rendered, at least coarsely
    bool hasBuffer() const;
    /// Whether what is seen of the page, or may be seen soon, has not been rendered
    bool needsRender() const;
    struct BufferMemory {
        std::size_t buffer = 0;  ///< what the buffer takes, or would take at the current zoom if there is none yet
        std::size_t textures = 0;
    };
    BufferMemory getBufferMemory() const;
    bool sampleBufferPixels(cairo_t* cr, double layoutRelX, double layoutRelY, double viewZoom) const;
    bool hasOverlayViews() const { return !this->overlayViews.empty(); }

    using PageTextureTile = xoj::gui::PageTextureTile;
    struct TextureSyncInfo {
        bool hasBuffer = false;
        bool scaledPreview = false;
        bool gaps = false;          ///< there is nothing to show in some of the visible area, not even coarsely
        bool needsNewPart = false;  ///< the visible area gets near the end of the rendered part
        size_t tilesUpdated = 0;
        gint64 pixelsCopied = 0;
    };

    uint64_t getBufferGeneration() const;
    void clearTextureCache();
    /**
     * The textures to show the page with, the lowest first. Only those over the visible area, given in page
     * coordinates, and near it are made.
     * @return false if nothing is rendered yet
     */
    bool syncAndCollectTextureTiles(double zoom, int dpiScale, const Range& visible,
                                    std::vector<PageTextureTile>& outTiles, TextureSyncInfo& info);
    void emitLoadingPlaceholderNodes(GtkSnapshot* snapshot, double posX, double posY, int displayWidth,
                                     int displayHeight, double zoom, int scale, double viewportW, double viewportH,
                                     gint64& outRasterPixels);
    void emitHoverNodes(GtkSnapshot* snapshot, double posX, double posY, double zoom, double surfaceScale,
                        gint64& outRasterPixels) const;
    Range getOverlayBoundsInLayout(xoj::util::Point<int> pos, double zoom) const;

    TextEditor* getTextEditor();
    /// What of the page is drawn by somebody else, to be left out when this view draws the page. UI thread only
    xoj::view::HiddenElementsPtr hiddenElements() const;

    /**
     * Returns a reference to the XojPage belonging to
     * this PageView
     */
    const PageRef getPage() const;

    XournalView* getXournal() const;

    /**
     * Returns the width of this XojPageView as displayed
     * on the display taking into account the current zoom
     */
    int getDisplayWidth() const;
    double getDisplayWidthDouble() const;
    /**
     * Returns the height of this XojPageView as displayed
     * on the display taking into account the current zoom
     */
    int getDisplayHeight() const;
    double getDisplayHeightDouble() const;

    /// Returns the position of the upper-left corner in Layout pixel-coordinates
    xoj::util::Point<int> getPixelPosition() const;

public:  // event handler
    bool onButtonPressEvent(const PositionInputData& pos);
    bool onButtonReleaseEvent(const PositionInputData& pos);
    bool onButtonDoublePressEvent(const PositionInputData& pos);
    bool onButtonTriplePressEvent(const PositionInputData& pos);
    bool onMotionNotifyEvent(const PositionInputData& pos);
    void onSequenceCancelEvent(DeviceId id);
    void onTapEvent(const PositionInputData& pos);
    void updateHover(const PositionInputData& pos);
    void clearHover(bool releasePdf = false);
    bool isConnectingTap() const;
    const std::optional<xoj::view::BindHighlight>& getHoverBindHighlight() const { return hoverBindHighlight; }

private:
    /// Double-click without Shift and Ctrl: opens the selected element at (x, y), or with a select tool the topmost one
    /// @return false if there is nothing that opens
    bool openElementAt(const PositionInputData& pos, double x, double y);
    bool activateTopmostAt(const PositionInputData& pos, double x, double y);

public:  // verbs for xoj::interaction::ElementInteraction::activate
    /// Opens (or moves the cursor of) the text editor at (x, y) in page coordinates
    void startText(double x, double y);
    /// The press which is under way does nothing more: another one takes its place before the release
    void cancelPress();
    /// Opens the LaTeX editor for the selected TeX image when the button of this press is released
    void editLatexOnRelease(const PositionInputData& pos);
    /// Opens the link editor when the button of this press is released
    void editLinkOnRelease();
    /**
     * Opens the label editor of a shape of this page, with the cursor at (x, y) in page coordinates. Returns false if
     * the shape is not on the page (any more).
     */
    bool startShapeLabel(ElementId shape, double x, double y);

public:  // for the gestures
    /// Whether the PDF page has text at (x, y), in page coordinates
    bool hasPdfTextAt(double x, double y);
    /// Shows the PDF toolbox at the location of an input event
    void showPdfToolbox(const PositionInputData& pos);
    /// Shows this page's link elements as the Link tool needs it, and ends that on the other pages
    LinkHandler& startLink();

    /**
     * This event fires after onButtonPressEvent and also
     * if no input sequence is actively running and a stylus button was pressed
     */
    bool onButtonClickEvent(const PositionInputData& pos);

    /**
     * This method actually repaints the XojPageView, triggering
     * a rerender call if necessary
     */
    bool paintPage(cairo_t* cr, GdkRectangle* rect);

    /// Drops a gesture which is done with what it showed (a laser pointer whose strokes have faded)
    void dropGesture(const InputHandler* gesture);

    void setGridCoordinates(xoj::util::Point<int> pos);
    xoj::util::Point<int> getGridCoordinates() const;

public:  // listener
    void rectChanged(xoj::util::Rectangle<double>& rect) override;
    void rangeChanged(Range& range) override;
    void pageChanged() override;
    void layersLookChanged() override;
    void elementChanged(const Element* elem) override;
    void elementsChanged(const std::vector<const Element*>& elements, const Range& range) override;

private:
    std::shared_ptr<XojPdfPage> getHitTestPage();

    void drawLoadingPage(cairo_t* cr);
    Range getPageRange() const;
    /// The visible area of the canvas in page coordinates. It may lie outside of the page.
    Range getCanvasArea() const;
    xoj::view::RenderTarget planRender(double zoom, int dpiScale) const;
    void resetRenderedPartsLocked();

    /// The link that reacts to the pointer there, with the keys that are held
    std::optional<xoj::interaction::FoundLink> linkAt(const PositionInputData& pos);
    /// Whether a click without Ctrl follows this link, for a tool that follows links on a click
    bool plainClickFollows(const xoj::interaction::FoundLink& link) const;
    /// Hover feedback for links: their look under the pointer, the link cursor and a tooltip naming the target
    void updateLinkHover(const PositionInputData& pos);
    void clearLinkHover();
    void setLinkHoverLook(std::shared_ptr<const xoj::view::LinkLook> look);

    /// Who a gesture belongs to
    struct GestureOwner {
        /// CanvasTool::gestureFamily() of the tool which started it, if a tool's factory did
        const void* family = nullptr;
        /// The tool which made it and the one which gave it input last
        const xoj::canvastool::CanvasTool* maker = nullptr;
        const xoj::canvastool::CanvasTool* user = nullptr;
    };

    /// Starts a gesture of the tool's factory. @return false if the tool has none
    bool startToolGesture(const xoj::canvastool::CanvasTool& tool, const PositionInputData& pos);
    /// The input sequence of the current gesture is over: drop it, keep it or set it aside, as it says
    void settleGesture();
    /// Makes a new gesture the running one and gives it the press
    void beginGesture(std::shared_ptr<InputHandler> gesture, const GestureOwner& owner, const PositionInputData& pos);
    void replaceGesture(std::shared_ptr<InputHandler> gesture, const GestureOwner& owner);
    /// Gives a new gesture the press which is under way, and shows its preview
    void pressNewGesture(const std::shared_ptr<InputHandler>& gesture);
    /// Gives the running gesture a motion. It can hand over to its successor.
    /// @return whether the gesture took the event
    bool moveGesture(const PositionInputData& pos);
    /// Drops the gesture if it is still the running one and says that it has done its work
    void dropIfFinished(const std::shared_ptr<InputHandler>& gesture);
    /// Ends the running gesture, if there is one, because something else starts
    void interruptGesture();
    /// Cancels the gesture which the last press started, if there is one
    void cancelGestureOfPress();
    /// Forgets the running gesture and removes what it draws
    void dropRunningGesture();
    void removeViewsOf(const InputHandler& gesture);

    void deleteView(xoj::view::OverlayView* v);

private:
    PageRef page;
    XournalView* xournal = nullptr;
    Settings* settings = nullptr;
    std::unique_ptr<StraightLineConstraintState> straightLineConstraint;
    std::unique_ptr<ShapeRecognizer> shapeRecognizer;
    std::optional<ShapeId> bindTargetAtPress;
    Layer* shapeRecognizerLayer = nullptr;
    /// The gesture which takes the input. Shared with the event it handles: it can be dropped from inside its own call
    std::shared_ptr<InputHandler> inputHandler;
    GestureOwner gestureOwner;
    /// The press which started the last gesture, for its successor
    struct GesturePress {
        PositionInputData pos;
        double zoom;
    };
    std::optional<GesturePress> gesturePress;
    /// Finished gestures which are still visible. Before overlayViews: their views are destroyed first
    std::vector<std::pair<GestureOwner, std::shared_ptr<InputHandler>>> lingeringGestures;

    std::vector<std::unique_ptr<xoj::view::OverlayView>> overlayViews;

    /**
     * The text editor
     */
    std::unique_ptr<TextEditor> textEditor;

    /**
     * For keeping old text changes to undo!
     */
    Text* oldtext;

    bool visible = false;
    bool selected = false;

    /// The page as RenderTarget::part of the last render has it: at a high zoom only what is near the visible area
    xoj::gui::RenderedPart buffer;
    /// All of the page, more coarsely, under the buffer. Only while the buffer is not the whole page
    xoj::gui::RenderedPart overview;
    mutable std::mutex drawingMutex;
    /// Counts the changes of buffer and overview
    uint64_t bufferGeneration = 0;
    /// Where a tool drew on the buffer while a job renders, which may have read the document before
    std::vector<Range> drawnWhileRendering;
    bool rendering = false;

    bool startEditingOnButtonRelease = false;
    bool inLatexDoubleClick = false;

    /**
     * Search handling
     */
    std::unique_ptr<SearchControl> search;

    /// What a render job draws with besides the document. Taken on the UI thread when the render is requested, as the
    /// job runs on a worker thread; a queued job stands for later requests too and takes the newest
    struct RenderLook {
        bool markAudioStroke = false;
        Color linkColor{0U};
        xoj::view::HiddenElementsPtr hidden;  ///< what the text editor draws instead
    };
    /// The text editor was just made: draws the page again without what the editor draws itself
    void redrawWhatTheTextEditorHides();
    /// Records what the next render job is to draw. With repaintRectMutex held, on the UI thread
    void requestLookLocked();
    /**
     * Records what the next render job is to render, if no job is under way which renders enough of the page for now.
     * With repaintRectMutex held, on the UI thread
     * @return whether a job is needed
     */
    bool requestTargetLocked(const xoj::view::RenderTarget& target);

    std::mutex repaintRectMutex;
    RenderLook requestedLook;
    std::vector<xoj::util::Rectangle<double>> rerenderRects;
    /// The page has changed: everything which is rendered of it is out of date
    bool rerenderComplete = false;
    /// requestedTarget has changed: what is rendered already is right
    bool renderNewTarget = false;
    bool sizeChanged = false;
    xoj::view::RenderTarget requestedTarget;
    /// requestedTarget is being rendered, or will be
    bool rerenderTargetScheduled = false;
    std::optional<std::uint64_t> pendingPreloadGeneration;

    xoj::util::Point<int> gridCoordinates;  ///< Coordinates in the layout grid


    DeviceId currentSequenceDeviceId;
    std::unique_ptr<xoj::view::HoverHighlight> hoverHighlight;
    std::optional<ShapeId> hoverBindTargetId;
    std::optional<xoj::view::BindHighlight> hoverBindHighlight;
    struct HoverSampleCache {
        double x = 0.0;
        double y = 0.0;
        double zoom = 0.0;
        ToolType toolType = TOOL_NONE;
        EraserType eraserType = ERASER_TYPE_NONE;
        ShapeToolKind shapeKind = ShapeToolKind::Rectangle;
        bool controlDown = false;
        bool hasTextEditor = false;
        bool hasSelection = false;
        bool hasSequence = false;
        size_t pdfPageNr = npos;
    };
    std::optional<HoverSampleCache> lastHoverSample;

    xoj::interaction::PageLinks links;
    bool linkHovered = false;
    std::shared_ptr<const xoj::view::LinkLook> linkHoverLook;
    /// A press that may follow a link on release: a click (no drag, no scroll) with a link-friendly tool, or a
    /// Ctrl+click with any tool (then the press is consumed and no stroke is started).
    struct LinkPress {
        LinkTargetPtr target;
        double x, y;              ///< press position (widget-relative to this page)
        double scrollX, scrollY;  ///< scroll position at the press: the Hand tool pans without moving the pointer
        bool consumed;
    };
    std::optional<LinkPress> linkPress;
    bool hoverPdfText = false;
    std::shared_ptr<XojPdfPage> hitTestPage;
    std::optional<size_t> hitTestPageNumber;


    friend class RenderJob;
    friend class InputHandler;
    friend class BaseSelectObject;
    friend class SelectObject;
    friend class PlayObject;
    friend class PdfFloatingToolbox;
    friend struct PageViewTestPeer;  // Reads the pending rerender rectangles

    /**
     * The Link Editor
     */
    std::unique_ptr<LinkHandler> linkHandler;
};
