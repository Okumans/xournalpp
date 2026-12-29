/*
 * Xournal++
 *
 * A tool of the canvas: what it is and how it behaves. What it is set to (colour, width, ...) is the state in
 * control/Tool.h; one CanvasTool is shared by the toolbar's Tool and the copies of the buttons.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <limits>    // for numeric_limits
#include <memory>    // for unique_ptr
#include <optional>  // for optional
#include <string>    // for string

#include "control/ToolEnums.h"                 // for ToolSpec, DrawingType
#include "control/commands/CommandRegistry.h"  // for CommandGroup
#include "gui/CursorIds.h"                     // for AVAILABLECURSORS
#include "model/PageRef.h"                     // for PageRef
#include "model/Stroke.h"                      // for StrokeTool

class Control;
class InputHandler;
class ToolHandler;
class XojPageView;

namespace xoj::stylebar {
class ToolStyle;
}

namespace xoj::canvastool {

/// The pointer over a page: one of the theme, or one drawn from the tool's settings
struct ToolCursor {
    enum class Drawn { NONE, PEN, HIGHLIGHTER, ERASER };
    Drawn drawn = Drawn::NONE;
    AVAILABLECURSORS themed = CRSR_TCROSS;  ///< if drawn is NONE

    ToolCursor() = default;
    ToolCursor(AVAILABLECURSORS themed): themed(themed) {}
    ToolCursor(Drawn drawn): drawn(drawn) {}
};

/// What the pointer depends on besides the tool
struct CursorState {
    bool overSmartSelectText = false;
    bool overLink = false;
    bool hidden = false;  ///< while typing
};

/// What is marked under the pointer while it hovers, beyond what the page view does for every tool
enum class HoverFeedback {
    NONE,
    ERASE_TARGET,  ///< the element a press would delete
    BIND_TARGET,   ///< the shape a new line would bind to
    PICK_TARGET,   ///< the element or the PDF text a press would take hold of
    LINK_ELEMENT   ///< the link element, with its target
};

/// Which clicks on a link follow it
enum class LinkClicks {
    WITH_CTRL,
    ALWAYS,
    BESIDE_ELEMENTS,  ///< A plain click takes hold of an element, also of a linked one; other links it follows
    NEVER             ///< The tool has its own ways with links
};

/// How a tool is shown in the lists which are made of the tools. The application's own have their places in menu and
/// toolbar, so they only say what the preferences of the buttons need.
struct ToolPresentation {
    std::string icon;         ///< The name of an icon, or the absolute path of an image
    std::string description;  ///< The tooltip of its button (empty: its name)
    CommandGroup group;       ///< Who added it: its submenu and the switch for its toolbar buttons
    std::string accelerator;  ///< Selects it, in the whole window
    std::string canvasKey;    ///< Selects it while the canvas has the keyboard
    bool toolbarButton = true;
    CommandPlace place{};  ///< Among the commands of the others, see CommandSpec::place
    /// Where the preferences of the buttons list it: smaller numbers first, equal ones in the order the tools were
    /// added. std::nullopt: it makes no sense on a button, and is listed only for a button which is set to it
    std::optional<int> buttonPlace = std::numeric_limits<int>::max();
};

/// The keys which are held down
struct HeldKeys {
    bool shift = false;
    bool control = false;
    bool alt = false;
};

/// What a press does with the elements which are selected already
enum class SelectionAtPress {
    ENDS,        ///< A press on them moves them; a press elsewhere ends the selection first
    STAYS,       ///< A press on them moves them; a press elsewhere is the tool's, which decides what becomes of them
    PASSED_OVER  ///< Every press is the tool's, as if nothing were selected
};

/// Where a gesture runs
struct GestureContext {
    XojPageView& view;
    Control& control;
    PageRef page;
};

class CanvasTool {
public:
    /**
     * @param id unique among the tools: "xournalpp.pen", "plugin.name.tool"
     * @param spec name, defaults, style capabilities and fixed answers. A tool which is not one of the application's
     *             has type TOOL_NONE; its name is its id.
     */
    CanvasTool(std::string id, const xoj::tool::ToolSpec& spec);
    virtual ~CanvasTool();
    CanvasTool(const CanvasTool&) = delete;
    CanvasTool& operator=(const CanvasTool&) = delete;

    const std::string& id() const { return identifier; }
    const xoj::tool::ToolSpec& spec() const { return toolSpec; }

    virtual ToolPresentation presentation() const { return {}; }
    virtual ToolCursor cursor(const CursorState&) const { return CRSR_TCROSS; }
    /// What the style row offers for it; nullptr: it has no style row
    virtual const xoj::stylebar::ToolStyle* style() const { return nullptr; }
    /// What the status line calls it, translated, as it is set now
    virtual const char* currentName(const ToolHandler& tools) const;
    /// What it draws stays on the page it started on
    virtual bool staysOnPage(DrawingType) const { return toolSpec.singlePage; }
    /// Its gesture gets the positions outside that page unclamped
    virtual bool takesEventsOffPage(DrawingType) const { return toolSpec.acceptsOutOfPage; }
    /// An ongoing gesture draws freehand: the canvas keeps every motion event and does not resize
    virtual bool isFreehand(DrawingType) const { return false; }
    /// Dragging scrolls the view and leaves the selection alone
    virtual bool pansView() const { return false; }
    /// Asked at the press and while the pointer moves. By default the tools which add to a selection with Shift do so.
    virtual SelectionAtPress selectionAtPress(const HeldKeys& keys) const;
    /// A press with Shift in the frame of a selection stays with the selection; a click there (no drag) adds the
    /// element under it which is not selected. Outside the frame the tool's gesture does that itself.
    virtual bool shiftClickInSelectionAdds() const { return false; }
    virtual LinkClicks linkClicks() const {
        return toolSpec.isPdfSelection ? LinkClicks::ALWAYS : LinkClicks::WITH_CTRL;
    }
    /// It edits text itself: a double press on a text does not need another tool for that, and the palette colours
    /// the text being written
    virtual bool editsText() const { return false; }
    /// New text boxes are its own: the formatting chosen while it is active is what the next one starts with
    virtual bool formatsNewText() const { return false; }
    /// What it opens stays for the user after a button which is set to it was released, such as a text being written:
    /// it is the chosen tool from then on
    virtual bool staysAfterButton() const { return formatsNewText(); }
    /// What it selects gets the floating bar (PdfFloatingToolbox::showForObjectSelection)
    virtual bool showsSelectionBar() const { return false; }
    /// The pointer changes while the button is down
    virtual bool pointerFollowsButton() const { return false; }
    /// Strokes snap to the set square and the compass
    virtual bool snapsToGeometryTool() const { return false; }
    /// Holding Alt picks a colour from the canvas (if the tool has a colour at all)
    virtual bool altPicksColor(DrawingType) const { return true; }
    /// The kind of the strokes it draws, if it draws strokes of one kind
    virtual std::optional<StrokeTool> strokeTool() const { return std::nullopt; }
    /// The opacity setting which the "fill opacity" command changes for it; OPACITY_NONE: it has none
    virtual OpacityFeature fillOpacity() const {
        return toolSpec.isPdfSelection ? OPACITY_SELECT_PDF_TEXT_MARKER : OPACITY_NONE;
    }
    /// Its strokes are tied to a running audio recording
    virtual bool recordsAudio() const { return false; }

    /**
     * The handler of one gesture, started by a press on a page; the page view gives it the events of the input
     * sequence. nullptr: the page view handles the tool's presses itself.
     */
    virtual std::unique_ptr<InputHandler> createGesture(const GestureContext&) const;
    /// False if a press does not hold the input device down: its release can be taken by the dialog it opens
    virtual bool tracksPressedInput() const { return true; }
    /// Elements without a recording are painted faded while the tool is active
    virtual bool fadesSilentElements() const { return false; }
    virtual HoverFeedback hoverFeedback(const ToolHandler&) const { return HoverFeedback::NONE; }
    /// Tools of one family take over each other's lingering gesture
    virtual const void* gestureFamily() const { return this; }

private:
    const std::string identifier;
    xoj::tool::ToolSpec toolSpec;
};

}  // namespace xoj::canvastool
