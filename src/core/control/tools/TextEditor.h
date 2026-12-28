/*
 * Xournal++
 *
 * Text editor gui (for Text Tool)
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>  // for shared_ptr, unique_ptr
#include <mutex>   // for timed_mutex
#include <optional>
#include <string>  // for string
#include <unordered_map>
#include <vector>

#include <gdk/gdk.h>      // for GdkEventKey
#include <glib.h>         // for gint, gboolean, gchar
#include <gtk/gtk.h>      // for GtkIMContext, GtkTextIter, GtkWidget
#include <pango/pango.h>  // for PangoAttrList, PangoLayout

#include "control/interaction/PageLinks.h"  // for FoundLink
#include "model/ElementHolder.h"            // for ElementHolder
#include "model/Font.h"
#include "model/Ids.h"  // for ElementId
#include "model/LinkTarget.h"
#include "model/OverlayBase.h"
#include "model/PageRef.h"        // for PageRef
#include "model/ShapeGeometry.h"  // for ShapeGeometry
#include "model/ShapeTypes.h"     // for ShapeId
#include "model/Text.h"
#include "util/Color.h"  // for Color
#include "util/Point.h"
#include "util/Range.h"
#include "util/raii/CStringWrapper.h"
#include "util/raii/GObjectSPtr.h"
#include "util/raii/GSourceURef.h"
#include "util/raii/PangoSPtr.h"
#include "view/HiddenElements.h"  // for HiddenElementsPtr

class Control;
class Layer;
class Shape;
class TextEditorCallbacks;
struct KeyEvent;
class FlyingClickableIcon;
class TextAlignment;

namespace xoj::util {
template <class T>
class DispatchPool;
template <class T>
struct Point;
};  // namespace xoj::util

namespace xoj::view {
class TextEditionView;
};

/// While text is typed it is not on the layer yet: as an ElementHolder the editor says what is to be written instead
class TextEditor: public OverlayBase, public ElementHolder {
public:
    TextEditor(Control* control, const PageRef& page, GtkWidget* xournalWidget, double x, double y);
    /**
     * @brief Label mode: edits the label of `labelTarget` (a shape of `page`) instead of a text box of the layer.
     * The edited text is a copy of the label, or a new centred text in the default font and the shape's colour.
     * It wraps and sits where the shape lays its label out. The shape hides its own label while the editor is open.
     * On finalisation the label is written back to the shape with one undo action (none if nothing changed); the
     * layer is never touched.
     */
    TextEditor(Control* control, const PageRef& page, GtkWidget* xournalWidget, Shape* labelTarget, double x, double y);
    virtual ~TextEditor();

    /// Writes the text back as closing the editor does, as one undo step (none if nothing changed), and stays open. The
    /// steps of the typing before can only be undone together from then on.
    void commit();

    InsertionOrder copyHeldElements(const Layer* layer) const override;
    std::vector<Replacement> copyReplacements(const Layer* layer) const override;

    /// The shape whose label is edited, or nullptr for a text box
    Shape* getLabelShape() const { return this->labelShape; }
    /// What of the page the editor draws itself: the text box it changes, or the shape whose label it edits. nullptr
    /// for a text which is not on the page yet. Only to compare with, as it may have been deleted.
    const Element* getHiddenElement() const;
    /// The same for who draws the page. To ask again after anything was written to the page
    xoj::view::HiddenElementsPtr getHiddenElements() const;

    /** Represents the different kinds of text selection */
    enum class SelectType { WORD, PARAGRAPH, ALL };

    /// The keyboard commands of the editor that a user looks up; the bindings are in TextEditorKeyBindings.h
    enum class Command {
        BOLD,
        ITALIC,
        UNDERLINE,
        STRIKETHROUGH,
        SUPERSCRIPT,
        SUBSCRIPT,
        HIGHLIGHT,
        LINK,
        LARGER_FONT,
        SMALLER_FONT,
        SELECT_ALL,
        DELETE_WORD_BEFORE,
        DELETE_WORD_AFTER,
        DELETE_TO_PARAGRAPH_START,
        DELETE_TO_PARAGRAPH_END,
    };
    struct Shortcut {
        const char* keys;         ///< Key cap text, e.g. "Ctrl+B"
        const char* description;  ///< Translated
    };
    static Shortcut shortcut(Command command);
    /// Every Command, in display order
    static std::vector<Shortcut> shortcuts();

    bool onKeyPressEvent(const KeyEvent& event);
    bool onKeyReleaseEvent(const KeyEvent& event);
    void setIMFocus(bool focused);
    /// Commit any open input-method composition into the buffer and reset the IM context.
    void commitImContext();
    /// The cursor goes there. Coordinates are in Page coordinates, as in the next two
    void placeCursor(double x, double y);
    void mousePressed(double x, double y);  ///< The start of a drag which marks text
    void mouseMoved(double x, double y);
    void mouseReleased();

    bool isEventInEditor(double x, double y) const;  ///< Coordinates are in Page coordinates
    /// The linked words at (x, y), in page coordinates
    std::optional<xoj::interaction::FoundLink> getLinkAt(double x, double y) const;

    /**
     * @brief Returns a pointer to the edited Text element.
     * Warning: The content of the Text element does not need to be up to date with the buffer's content
     * Use `updateTextElementContent` to sync them
     */
    Text* getTextElement() const;
    /// The element which closing the editor leaves in the layer, if the text is not empty: the one which was opened if
    /// nothing was changed (the edited copy is then dropped), else the one of getTextElement()
    Text* getElementAfterClosing();
    const PageRef& getPage() const { return this->page; }
    Layer* getLayer() const { return this->layer; }
    /// The layer the edited element is in, or the selected one if that layer is gone
    Layer* resolveOriginatingLayer() const;

    bool bufferEmpty() const;

    void setFont(XojFont font);
    /// Changes the family only: weight, style and size are kept. Without selection: the whole text box.
    void setFontFamily(const std::string& family);
    void setBold(bool bold);
    void setItalic(bool italic);
    void setAttribute(Text::InlineAttribute attribute, bool enabled);
    /// Highlights the selection, or the text typed next; no color removes the highlight
    void setHighlight(std::optional<Color> highlight);
    /// Turns the highlight on, in the color used last (ToolHandler::getTextHighlightColor), or off
    void setHighlighted(bool highlighted);
    /// Makes the bytes [start, end) of the text a link; nullptr removes the links there
    void setLink(size_t start, size_t end, const LinkTargetPtr& link);

    /// What a link command is about: the selection, else the whole link at the cursor, else the word there
    struct WordsToLink {
        size_t start;  ///< in bytes
        size_t end;
        /// The link they have (nullptr: none), or nothing if there are several or only a part is a link
        std::optional<LinkTargetPtr> current;
    };
    /// Nothing if nothing is selected and the cursor is at no word
    std::optional<WordsToLink> getWordsToLink() const;
    /// Around these words, in page coordinates
    Range getBoundsOf(const WordsToLink& words) const;
    void setFontSize(double size);
    void adjustFontSize(double delta);
    void updateFormattingActions() const;

    /**
     * What the style bar shows: the formatting at the cursor (including the pending typing style), or over the
     * selection. An empty optional means the selection is mixed.
     */
    struct FormatState {
        std::optional<std::string> fontFamily;
        std::optional<double> fontSize;
        std::optional<bool> bold;
        std::optional<bool> italic;
        std::optional<bool> underline;
        std::optional<bool> strikethrough;
        std::optional<bool> superscript;
        std::optional<bool> subscript;
        std::optional<Color> color;
        /// Inner nullopt: no highlight
        std::optional<std::optional<Color>> highlight;
        /// The link of the selection, or the one at the cursor; nullptr: none
        std::optional<LinkTargetPtr> link;
        TextAlignment::Value alignment = TextAlignment::LEFT;
        bool justify = false;
    };
    FormatState getFormatState() const;

    /// Font at the cursor (the pending typing font if any), or at the start of the selection
    XojFont getCurrentFont() const;
    /// Colour at the cursor (alpha forced to 255), or at the start of the selection
    Color getCurrentColor() const;
    bool isCurrentBold() const;
    bool isCurrentItalic() const;
    /// Whether the whole selection (or the cursor's typing style) has the attribute
    bool isCurrentAttribute(Text::InlineAttribute attribute) const;
    /// Whether the whole selection (or the cursor's typing style) has one highlight color
    bool isCurrentHighlighted() const;
    TextAlignment::Value getCurrentAlignment() const;
    bool getCurrentJustify() const;
    /// The editor is on the label of a linear shape: always centred, no alignment, no justify
    bool isLinearLabel() const;
    void setColor(Color color);
    void setAlignment(TextAlignment al);
    void setJustify(bool justify);
    void setAlignmentAndJustify(TextAlignment al, bool justify);

    PangoLayout* getUpToDateLayout() const;

    const std::shared_ptr<xoj::util::DispatchPool<xoj::view::TextEditionView>>& getViewPool() const;

    Color getSelectionColor() const;
    Color getLinkColor() const;

    const Range& getCursorBox() const;
    inline const Range& getContentBoundingBox() const { return previousBoundingBox; }
    inline const Text::Boxes& getBoxes() const { return boxes; }
    inline double getCurrentWrapWidth() const { return currentWrapWidth; }

    bool isCursorVisible() const;

    void deleteFromCursor(GtkDeleteType type, int count);
    void copyToClipboard() const;
    void cutToClipboard();
    void pasteFromClipboard();
    void selectAtCursor(TextEditor::SelectType ty);

    bool canUndoTextEdit() const;
    bool canRedoTextEdit() const;
    bool undoTextEdit();
    bool redoTextEdit();

    void onViewCreation() const;  ///< Call upon creation of a view

private:
    void toggleOverwrite();
    void toggleBoldFace();
    void toggleItalicFace();
    template <Text::InlineAttribute attribute>
    void toggleAttribute() {
        setAttribute(attribute, !currentAttribute(attribute));
    }
    void toggleHighlight();
    void editLink();
    void increaseFontSize();
    void decreaseFontSize();
    void moveCursor(GtkMovementStep step, int count, bool extendSelection);
    void backspace();
    void linebreak();
    void tabulation();

    void afterFontChange();
    void replaceBufferContent(const std::string& text);

    GtkTextTag* getFontTag(const XojFont& font);
    GtkTextTag* getColorTag(Color color);
    GtkTextTag* getHighlightTag(Color highlight);
    GtkTextTag* getLinkTag(const LinkTargetPtr& link);
    GtkTextTag* getAttributeTag(uint32_t attributes, const XojFont& font);
    uint32_t getAttributesAtIterator(const GtkTextIter& iter) const;
    bool currentAttribute(Text::InlineAttribute attribute) const;
    XojFont getFontAtIterator(const GtkTextIter& iter) const;
    std::optional<Color> getColorAtIterator(const GtkTextIter& iter) const;
    std::optional<Color> getHighlightAtIterator(const GtkTextIter& iter) const;
    LinkTargetPtr getLinkAtIterator(const GtkTextIter& iter) const;
    void clearFontTags();
    void applyModelStylesToBuffer();
    void applyTypingStyle(size_t start, size_t end);
    /// The style of the character at the iterator (at the end of the buffer: of the last one), without a range
    Text::StyleRun getStyleAtIterator(const GtkTextIter& iter) const;
    /// The style of the text typed next
    Text::StyleRun getTypingStyle() const;
    bool getSelectionByteRange(size_t& start, size_t& end) const;
    /// The bounds of the word at the cursor. False if there is none.
    bool getWordAtCursor(GtkTextIter& start, GtkTextIter& end) const;
    bool currentFontAttribute(bool bold) const;
    void formatSelection(const std::function<void(size_t, size_t)>& formatter);
    /// One undo step; the selection stays
    void formatRange(size_t start, size_t end, const std::function<void(size_t, size_t)>& formatter);

    /// The style chosen for the text typed next, where it differs from the text around the cursor. It is forgotten when
    /// the cursor moves in a text which is not empty. A new style that can be chosen before typing needs a member here
    /// and a line in applyTo() and in applyTypingStyle().
    struct TypingStyle {
        std::optional<XojFont> font;
        std::optional<Color> color;
        std::optional<uint32_t> attributes;
        /// Inner nullopt: the text typed next has no highlight, whatever is around it
        std::optional<std::optional<Color>> highlight;

        bool operator==(const TypingStyle&) const = default;
        void applyTo(Text::StyleRun& run) const;
    };

    struct TextEditState {
        std::string text;
        std::vector<Text::StyleRun> styleRuns;
        XojFont font;
        Color color;
        double wrapWidth = -1;
        int alignment = 0;
        bool justify = false;
        TypingStyle typing;
        size_t cursorOffset = 0;
        size_t selectionBoundOffset = 0;
        xoj::util::Point<double> origin{0., 0.};
    };

    TextEditState captureTextEditState() const;
    void restoreTextEditState(const TextEditState& state);
    void initializeTextEditHistory();
    void prepareTextEditHistory();
    void recordTextEditHistory();
    void beginTextEditHistoryGroup();
    void endTextEditHistoryGroup();
    void updateTextEditUndoActions() const;
    void notifyStyleBar() const;

    /// What the document lacks while the editor is open. Never changed once made, and with everything calculated that
    /// saving it asks for: other threads and the crash handler copy it.
    struct UncommittedWork {
        const Layer* layer;
        const Element* instead;               ///< The outdated element on the layer. nullptr: the text is a new one
        std::shared_ptr<const Element> copy;  ///< nullptr: the text has been emptied
        std::string content;                  ///< To tell whether something changed since
    };
    /// To call after every change of the text element: compares it with the document
    void noteUncommittedWork();
    void setUncommittedWork(std::shared_ptr<const UncommittedWork> work);
    std::shared_ptr<const UncommittedWork> getUncommittedWork() const;
    /// Writes the uncommitted work to the document, as one undo step. Unless `keepOpen`, the text element is given
    /// away.
    void writeBack(bool keepOpen);
    void writeBackText(bool keepOpen);
    void writeBackLabel(bool keepOpen);

    void finalizeEdition();
    /// nullptr: the shape left the page. The caller holds the document lock
    Layer* findLayerOfLabelShape() const;
    /// Whether writing back leaves the opened element in `target` as it is
    bool keepsOriginal(const Layer& target) const;
    void initializeEditionAt(double x, double y);
    void initializeLabelEdition();
    /// Label mode: centres the text block on the shape's label box for the current text height
    void placeLabelText();

private:
    /**
     * @brief Add the text to the provided Pango layout.
     * The added text contains both this->text, and the preedit string of the Input Method (this->preeditstring)
     * This function also sets up the attributes of the preedit string (typically underlined)
     */
    void setTextToPangoLayout(PangoLayout* pl) const;

    void setSelectionAttributesToPangoLayout(PangoLayout* pl) const;

    void updateBoxes();
    void repaintEditor(bool sizeChanged = true);

    /**
     * @brief Compute the cursor's location
     * @return The bounding box of the cursor, in TextBox coordinates (i.e before applying this->transformationMatrix)
     *          The bounding box is returned even if the cursor is currently not visible (blinking...)
     * WARNING: The returned box may have width == 0 (if in insertion mode or at the end of a line). In this case, the
     *          width of the displayed cursor should be decided by the view class (depending on zoom for instance)
     */
    Range computeCursorBox() const;

    void repaintCursorAfterChange();
    void resetImContext();

    /// Insert the text read from the clipboard (replacing the selection) as a single undoable edit.
    /// A web address makes the selected words a link instead, unless they are an address themselves.
    void insertPastedText(const char* text);

    static void iMCommitCallback(GtkIMContext* context, const gchar* str, TextEditor* te);
    static void iMPreeditChangedCallback(GtkIMContext* context, TextEditor* te);
    static bool iMRetrieveSurroundingCallback(GtkIMContext* context, TextEditor* te);
    static bool imDeleteSurroundingCallback(GtkIMContext* context, gint offset, gint n_chars, TextEditor* te);

    void moveCursorIterator(const GtkTextIter* newLocation, gboolean extendSelection);

    void computeVirtualCursorPosition();
    void jumpALine(GtkTextIter* textIter, int count);

    void findPos(GtkTextIter* iter, double x, double y) const;
    void markPos(double x, double y, bool extendSelection);  ///< Coordinates are in Text coordinates

    void contentsChanged(bool forceCreateUndoAction = false);
    void updateCursorBox();
    void updateDraggableIcons() const;  ///< Update the position of the handles

    void updateTextElementContent();

    static void blinkCallback(TextEditor* te);

private:
    Control* control;
    PageRef page;
    Layer* layer = nullptr;

    /**
     * @brief Pointer to the main window's widget. Used for fetching settings and clipboards, and ringing the bell.
     */
    GtkWidget* xournalWidget;

    /**
     * @brief Text element under edition, clone of the original Text element (if any)
     */
    std::unique_ptr<Text> textElement;
    Text* originalTextElement = nullptr;
    /// The serialized form of originalTextElement as the editor took it over, or wrote it last
    std::string openedAs;

    /// Only the UI thread replaces it. Bounded waits: a crash may leave the mutex locked for good
    std::shared_ptr<const UncommittedWork> uncommitted;
    mutable std::timed_mutex uncommittedMutex;

    /// Label mode: the shape whose label is edited (nullptr for a text box), and what it had when editing started or
    /// when the label was last written back
    Shape* labelShape = nullptr;
    ElementId labelShapeId = ElementId::NONE;
    std::unique_ptr<Text> labelBefore;
    ShapeGeometry labelGeometryBefore{};

    xoj::util::GObjectSPtr<GtkIMContext> imContext;
    bool imFocused = false;
    xoj::util::GObjectSPtr<GtkTextBuffer> buffer;
    /// Cancelled when the editor is deleted, to ignore the result of pending asynchronous clipboard reads
    xoj::util::GObjectSPtr<GCancellable> pasteCancellable{g_cancellable_new(), xoj::util::adopt};
    xoj::util::GObjectSPtr<PangoLayout> layout;

    std::unordered_map<std::string, GtkTextTag*> fontTags;
    std::unordered_map<uint32_t, GtkTextTag*> colorTags;
    std::unordered_map<uint32_t, GtkTextTag*> highlightTags;
    std::unordered_map<std::string, GtkTextTag*> linkTags;
    std::unordered_map<std::string, GtkTextTag*> attributeTags;
    TypingStyle typing;

    std::vector<TextEditState> textEditHistory;
    size_t textEditHistoryIndex = 0;
    size_t textEditHistoryGroupDepth = 0;
    bool restoringTextEditHistory = false;

    enum class LayoutStatus { UP_TO_DATE, NEEDS_ATTRIBUTES_UPDATE, NEEDS_PARAMETERS_UPDATE, NEEDS_COMPLETE_UPDATE };
    mutable LayoutStatus layoutStatus;

    // InputMethod preedit data
    int preeditCursor;
    xoj::util::PangoAttrListSPtr preeditAttrList;
    xoj::util::OwnedCString preeditString;

    /**
     * @brief Tracks the bounding box of the editor from the last render.
     *
     * Because adding or deleting lines may cause the size of the bounding box to change,
     * we need to repaint the union of the current and previous bboxes.
     */
    Range previousBoundingBox;

    /// @brief Tracks the Pango boxes of the editor from the last render.
    Text::Boxes boxes;

    Range cursorBox;  ///< in Text coordinates

    std::shared_ptr<xoj::util::DispatchPool<xoj::view::TextEditionView>> viewPool;

    std::unique_ptr<FlyingClickableIcon> moveIcon;
    std::unique_ptr<FlyingClickableIcon> extendIcon;

    double currentWrapWidth;  ///< Wrap width. May differ from textElement->getWrap() while resizing the text area

    /**
     * (The virtual cursor is used when moving the cursor vertically (e.g. pressing up arrow), to get a good "vertical
     * move" feeling, even if we pass by (say) an empty line)
     */
    struct VirtualCursorPosition {
        int pangoLineNumber = 0;  ///< Line number in displayed text
        int abscissa = 0;         ///< In Pango coordinates
    } virtualCursorPosition;

    // cursor blinking timings. In millisecond.
    unsigned int cursorBlinkingTimeOn = 0;
    unsigned int cursorBlinkingTimeOff = 0;
    xoj::util::GSourceURef blinkTimer;
    bool cursorBlink = true;

    bool needImReset = false;
    bool mouseDown = false;
    /// After a double/triple click, a drag extends the selection by whole words/paragraphs from the clicked one.
    struct MultiClickAnchor {
        SelectType type;
        int start;  ///< char offsets of the word/paragraph that was clicked
        int end;
    };
    std::optional<MultiClickAnchor> multiClickAnchor;
    bool cursorOverwrite = false;
    bool cursorVisible = false;

    // In a blinking period, how much time is the cursor visible vs not visible
    static constexpr unsigned int CURSOR_ON_MULTIPLIER = 2;
    static constexpr unsigned int CURSOR_OFF_MULTIPLIER = 1;
    static constexpr unsigned int CURSOR_DIVIDER = CURSOR_ON_MULTIPLIER + CURSOR_OFF_MULTIPLIER;

    struct KeyBindings;
    static const KeyBindings keyBindings;
    friend struct TextEditorTestPeer;
};
