#include "TextEditor.h"

#include <algorithm>
#include <chrono>  // for seconds
#include <cmath>
#include <cstring>       // for strcmp, size_t
#include <memory>        // for allocator, make_unique, __shared_p...
#include <mutex>         // for unique_lock
#include <shared_mutex>  // for shared_lock
#include <string>        // for std::string()
#include <tuple>         // for tie
#include <utility>       // for move
#include <vector>

#include <gdk/gdkkeysyms.h>  // for GDK_KEY_B, GDK_KEY_ISO_Enter, GDK_...
#include <glib-object.h>     // for g_object_get, g_object_unref, G_CA...
#include <gtk/gtk.h>

#include "control/AudioController.h"
#include "control/Control.h"  // for Control
#include "control/ToolHandler.h"
#include "control/actions/ActionDatabase.h"
#include "control/canvastool/CanvasTool.h"
#include "control/settings/Settings.h"
#include "control/stylebar/StyleBarController.h"  // for StyleBarController
#include "control/stylebar/StyleBarModel.h"       // for uniform
#include "control/toolstyle/StyleController.h"    // for StyleController
#include "control/zoom/ZoomControl.h"             // for ZoomControl
#include "gui/FlyingClickableIcon.h"
#include "gui/MainWindow.h"       // for MainWindow
#include "gui/XournalView.h"      // for XournalView
#include "gui/XournalppCursor.h"  // for XournalppCursor
#include "model/Document.h"       // for Document
#include "model/DocumentWrite.h"  // for DocumentWrite
#include "model/Font.h"           // for XojFont
#include "model/Layer.h"          // for Layer
#include "model/Shape.h"          // for Shape
#include "model/ShapeBinding.h"
#include "model/ShapeLabelLayout.h"  // for sameLabel
#include "model/Text.h"              // for Text
#include "model/TextAlignment.h"     // for TextAlignment
#include "model/XojPage.h"           // for XojPage
#include "undo/BoundArrows.h"        // for ChangeInPlace
#include "undo/EditRecorder.h"       // for EditRecorder
#include "undo/ElementSteps.h"       // for insertText
#include "undo/ShapeLabelUndoAction.h"
#include "undo/UndoRedoHandler.h"  // for UndoRedoHandler
#include "util/Assert.h"
#include "util/DispatchPool.h"
#include "util/Range.h"
#include "util/glib_casts.h"  // for wrap_for_once_v
#include "util/matrix/RectangleMultiply.h"
#include "util/raii/CStringWrapper.h"
#include "util/raii/GLibGuards.h"  // for GErrorGuard, out_ptr
#include "util/safe_casts.h"       // for round_cast, as_unsigned
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/ObjectOutputStream.h"
#include "view/LinkedWords.h"  // for linkedWordsOf
#include "view/overlays/TextEditionView.h"

#include "TextEditorKeyBindings.h"

class UndoAction;

static constexpr auto MOVE_ICON_NAME = "xopp-move";
static constexpr auto EXTEND_ICON_NAME = "xopp-wrap";
static constexpr size_t MAX_TEXT_EDIT_HISTORY = 256;
/// 60 %, of G_MAXUINT16
static constexpr guint16 SELECTION_ALPHA_ON_HIGHLIGHT = 0x9999;

namespace {
GQuark fontTagQuark() {
    static const GQuark quark = g_quark_from_static_string("xournalpp-font-tag");
    return quark;
}

GQuark colorTagQuark() {
    static const GQuark quark = g_quark_from_static_string("xournalpp-color-tag");
    return quark;
}

GQuark attrTagQuark() {
    static const GQuark quark = g_quark_from_static_string("xournalpp-inline-attributes");
    return quark;
}

GQuark highlightTagQuark() {
    static const GQuark quark = g_quark_from_static_string("xournalpp-highlight-tag");
    return quark;
}

GQuark linkTagQuark() {
    static const GQuark quark = g_quark_from_static_string("xournalpp-link-tag");
    return quark;
}

/// The value of the first tag that carries one under `quark`. At the end of the buffer: of the last character.
template <class T>
std::optional<T> tagValueAt(GtkTextIter iter, GQuark quark) {
    if (gtk_text_iter_is_end(&iter) && !gtk_text_iter_is_start(&iter)) {
        gtk_text_iter_backward_char(&iter);
    }
    std::optional<T> result;
    GSList* tags = gtk_text_iter_get_tags(&iter);
    for (GSList* item = tags; item != nullptr && !result; item = item->next) {
        if (const auto* value = static_cast<const T*>(g_object_get_qdata(G_OBJECT(item->data), quark))) {
            result = *value;
        }
    }
    g_slist_free(tags);
    return result;
}

template <class T>
void setTagValue(GtkTextTag* tag, GQuark quark, T value) {
    g_object_set_qdata_full(
            G_OBJECT(tag), quark, new T(std::move(value)), +[](gpointer p) { delete static_cast<T*>(p); });
}
/// Everything that is kept of a text, to tell whether an edit changed anything: what the clipboard carries of it, so
/// that a new property of Text cannot be missed here
std::string serialized(const Text& text) {
    text.getNaturalSize();  // serialize() writes the cached size as it is
    ObjectOutputStream out(new BinObjectEncoding());
    text.serialize(out);
    GString* data = out.stealData();
    std::string result(data->str, data->len);
    g_string_free(data, true);
    return result;
}
}  // namespace

/** GtkTextBuffer helper functions **/
static auto getIteratorAtCursor(GtkTextBuffer* buffer) -> GtkTextIter {
    GtkTextIter cursorIter = {nullptr};
    gtk_text_buffer_get_iter_at_mark(buffer, &cursorIter, gtk_text_buffer_get_insert(buffer));
    return cursorIter;
}

/**
 * @brief Compute the byte offset of an iterator in the GtkTextBuffer
 *
 * NB: This is much faster than relying on g_utf8_offset_to_pointer
 */
static auto getByteOffsetOfIterator(GtkTextIter it) -> int {
    // Bytes from beginning of line to iterator
    int pos = gtk_text_iter_get_line_index(&it);
    gtk_text_iter_set_line_index(&it, 0);
    // Count bytes of previous lines
    while (gtk_text_iter_backward_line(&it)) {
        pos += gtk_text_iter_get_bytes_in_line(&it);
    }
    return pos;
}

static auto getByteOffsetOfCursor(GtkTextBuffer* buffer) -> int {
    return getByteOffsetOfIterator(getIteratorAtCursor(buffer));
}

/**
 * @brief Get an iterator at the prescribed byte index.
 *
 * NB: This is much faster than relying on g_utf8_pointer_to_offset for long texts
 */
static auto getIteratorAtByteOffset(GtkTextBuffer* buf, int byteIndex) {
    xoj_assert(byteIndex >= 0);
    GtkTextIter it = {nullptr};
    gtk_text_buffer_get_start_iter(buf, &it);

    // Fast forward to the beginning of the line containing our target destination
    for (int linelength = gtk_text_iter_get_bytes_in_line(&it);
         linelength <= byteIndex && gtk_text_iter_forward_line(&it);
         byteIndex -= std::exchange(linelength, gtk_text_iter_get_bytes_in_line(&it))) {}

    if (!gtk_text_iter_is_end(&it)) {
        gtk_text_iter_set_line_index(&it, byteIndex);
    }
    // else { // byteIndex was either past-the-end or pointed to the end }

    return it;
}

static auto cloneToCString(GtkTextBuffer* buf) {
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(buf, &start, &end);
    return xoj::util::OwnedCString::assumeOwnership(gtk_text_iter_get_text(&start, &end));
}

/**
 * @brief Clone the buffer's content
 *
 * This is pretty inefficient: the text gets copied twice
 */
static auto cloneToStdString(GtkTextBuffer* buf) -> std::string { return cloneToCString(buf).get(); }

/**
 * @brief Clone the buffer's content and insert a string into the clone
 * This makes one less copy operation over using cloneToStdString followed by insert()
 * (The text is copied "only" twice, and not three times)
 */
static auto cloneWithInsertToStdString(GtkTextBuffer* buf, std::string_view insertedStr) -> std::string {
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(buf, &start, &end);
    GtkTextIter insertionPoint = getIteratorAtCursor(buf);

    auto firstHalf = xoj::util::OwnedCString::assumeOwnership(gtk_text_iter_get_text(&start, &insertionPoint));
    auto secondHalf = xoj::util::OwnedCString::assumeOwnership(gtk_text_iter_get_text(&insertionPoint, &end));

    std::string_view str1(firstHalf);
    std::string_view str2(secondHalf);

    std::string res;
    res.reserve(str1.length() + str2.length() + insertedStr.length());
    res += str1;
    res += insertedStr;
    res += str2;

    return res;
}

TextEditor::TextEditor(Control* control, const PageRef& page, GtkWidget* xournalWidget, double x, double y):
        TextEditor(control, page, xournalWidget, nullptr, x, y) {}

TextEditor::TextEditor(Control* control, const PageRef& page, GtkWidget* xournalWidget, Shape* labelTarget, double x,
                       double y):
        control(control),
        page(page),
        xournalWidget(xournalWidget),
        imContext(gtk_im_multicontext_new(), xoj::util::adopt),
        buffer(gtk_text_buffer_new(nullptr), xoj::util::adopt),
        viewPool(std::make_shared<xoj::util::DispatchPool<xoj::view::TextEditionView>>()) {
    // Informs the windowing system of the selection -- i.e. for accessibility purposes
    gtk_text_buffer_add_selection_clipboard(buffer.get(), gtk_widget_get_primary_clipboard(this->xournalWidget));

    if (labelTarget) {
        this->labelShape = labelTarget;
        this->initializeLabelEdition();
    } else {
        this->initializeEditionAt(x, y);
    }

    {  // Get cursor blinking settings
        GtkSettings* settings = gtk_widget_get_settings(this->xournalWidget);
        g_object_get(settings, "gtk-cursor-blink", &this->cursorBlink, nullptr);
        if (this->cursorBlink) {
            int tmp = 0;
            g_object_get(settings, "gtk-cursor-blink-time", &tmp, nullptr);
            xoj_assert(tmp >= 0);
            auto cursorBlinkingPeriod = static_cast<unsigned int>(tmp);
            this->cursorBlinkingTimeOn = cursorBlinkingPeriod * CURSOR_ON_MULTIPLIER / CURSOR_DIVIDER;
            this->cursorBlinkingTimeOff = cursorBlinkingPeriod - this->cursorBlinkingTimeOn;
        }
    }

    gtk_im_context_set_client_widget(this->imContext.get(), this->xournalWidget);
    g_signal_connect(this->imContext.get(), "commit", G_CALLBACK(iMCommitCallback), this);
    g_signal_connect(this->imContext.get(), "preedit-changed", G_CALLBACK(iMPreeditChangedCallback), this);
    g_signal_connect(this->imContext.get(), "retrieve-surrounding", G_CALLBACK(iMRetrieveSurroundingCallback), this);
    g_signal_connect(this->imContext.get(), "delete-surrounding", G_CALLBACK(imDeleteSurroundingCallback), this);
    setIMFocus(gtk_widget_has_focus(this->xournalWidget));

    if (this->originalTextElement || this->labelBefore) {
        // If editing a preexisting text (or label), put the cursor at the right location
        this->placeCursor(x, y);
    } else if (this->cursorBlink) {
        blinkCallback(this);
    } else {
        this->cursorVisible = true;
    }

    this->initializeTextEditHistory();
    control->getDocument()->addElementHolder(this);

    if (this->labelShape) {
        // A label is placed and wrapped by its shape: no move or wrap handles
        return;
    }

    this->moveIcon = [&]() {
        auto icon = std::make_unique<FlyingClickableIcon>(control->getWindow(), MOVE_ICON_NAME,
                                                          FlyingClickableIcon::Anchor::SOUTH_EAST);

        GtkWidget* w = icon->getWidget();

        gtk_widget_add_css_class(w, "TL");
        GtkGesture* drag = gtk_gesture_drag_new();
        gtk_widget_add_controller(w, GTK_EVENT_CONTROLLER(drag));

        icon->addSignal(G_OBJECT(drag), g_signal_connect(drag, "drag-begin",
                                                         G_CALLBACK(+[](GtkGestureDrag*, gdouble, gdouble, gpointer p) {
                                                             static_cast<TextEditor*>(p)->prepareTextEditHistory();
                                                         }),
                                                         this));
        icon->addSignal(G_OBJECT(drag),
                        g_signal_connect(drag, "drag-update",
                                         G_CALLBACK(+[](GtkGestureDrag*, gdouble offsetX, gdouble offsetY, gpointer p) {
                                             // Warning: because the icon is moved, the parameters offsetX and offsetY
                                             // are NOT relative to the starting point, but rather to the last update's
                                             // position.
                                             auto* self = static_cast<TextEditor*>(p);
                                             if (!self->viewPool->empty()) {
                                                 // We use the first view as the main view
                                                 auto* text = self->getTextElement();
                                                 const auto zoom = self->viewPool->front().getZoom();
                                                 const xoj::util::Point<double> move(offsetX / zoom, offsetY / zoom);
                                                 auto newBox = self->previousBoundingBox;
                                                 newBox.translate(move.x, move.y);
                                                 if (newBox.minX > 0 && newBox.maxX < self->page->getWidth() &&
                                                     newBox.minY > 0 && newBox.maxY < self->page->getHeight()) {
                                                     // The text stays entirely in the page
                                                     text->move(move.x, move.y);
                                                     self->repaintEditor(true);
                                                 }
                                             }
                                         }),
                                         this));
        icon->addSignal(G_OBJECT(drag), g_signal_connect(drag, "drag-end",
                                                         G_CALLBACK(+[](GtkGestureDrag*, gdouble, gdouble, gpointer p) {
                                                             static_cast<TextEditor*>(p)->recordTextEditHistory();
                                                         }),
                                                         this));
        return icon;
    }();
    this->extendIcon = [&]() {
        auto icon = std::make_unique<FlyingClickableIcon>(control->getWindow(), EXTEND_ICON_NAME,
                                                          FlyingClickableIcon::Anchor::SOUTH_WEST);

        GtkWidget* w = icon->getWidget();

        gtk_widget_add_css_class(w, "TR");
        GtkGesture* drag = gtk_gesture_drag_new();
        gtk_widget_add_controller(w, GTK_EVENT_CONTROLLER(drag));

        icon->addSignal(G_OBJECT(drag),
                        g_signal_connect(drag, "drag-begin",
                                         G_CALLBACK(+[](GtkGestureDrag*, gdouble startX, gdouble startY, gpointer p) {
                                             auto* self = static_cast<TextEditor*>(p);
                                             self->prepareTextEditHistory();
                                             if (self->currentWrapWidth == Text::NO_WRAP) {
                                                 // In the text's own units, not the page's
                                                 self->currentWrapWidth = self->boxes.theoreticalSize.width;
                                             }
                                         }),
                                         this));
        icon->addSignal(G_OBJECT(drag),
                        g_signal_connect(drag, "drag-update",
                                         G_CALLBACK(+[](GtkGestureDrag*, gdouble offsetX, gdouble offsetY, gpointer p) {
                                             // Warning: because the icon is moved, the parameters offsetX and offsetY
                                             // are NOT relative to the starting point, but rather to the last update's
                                             // position.
                                             auto* self = static_cast<TextEditor*>(p);
                                             if (self->viewPool->empty()) {
                                                 // We use the first view as the main view. Return if there is none.
                                                 return;
                                             }
                                             auto o = xoj::util::Point<double>(offsetX, offsetY) /
                                                      self->viewPool->front().getZoom();
                                             auto wrapVector =
                                                     self->getTextElement()->getTransformation().applyToVector(
                                                             {self->currentWrapWidth, 0});
                                             double len = wrapVector.distance({0, 0});
                                             /// signed length of the projection of the offset onto the wrap vector
                                             double ps = (wrapVector.x * o.x + wrapVector.y * o.y) / len;
                                             if (ps <= -len) {
                                                 // This means non-positive wrapping width
                                                 return;
                                             }
                                             double ratio = 1. + ps / len;
                                             auto newWrapPos = wrapVector * ratio + self->getTextElement()->getOrigin();
                                             if (newWrapPos.x < 0 || newWrapPos.x > self->page->getWidth() ||
                                                 newWrapPos.y < 0 || newWrapPos.y > self->page->getHeight()) {
                                                 // The wrapping handle lands out of the page
                                                 return;
                                             }

                                             // The move is valid
                                             self->currentWrapWidth *= ratio;
                                             self->layoutStatus = LayoutStatus::NEEDS_PARAMETERS_UPDATE;
                                             self->repaintEditor(true);
                                         }),
                                         this));
        icon->addSignal(G_OBJECT(drag),
                        g_signal_connect(drag, "drag-end",
                                         G_CALLBACK(+[](GtkGestureDrag*, gdouble offsetX, gdouble offsetY, gpointer p) {
                                             auto* self = static_cast<TextEditor*>(p);
                                             self->textElement->setWrap(self->currentWrapWidth);
                                             // A click which did not move the handle has not told the layout yet
                                             self->layoutStatus = LayoutStatus::NEEDS_PARAMETERS_UPDATE;
                                             self->repaintEditor(true);
                                             self->recordTextEditHistory();
                                         }),
                                         this));
        icon->addSignal(G_OBJECT(drag),
                        g_signal_connect(drag, "cancel", G_CALLBACK(+[](GtkGesture*, GdkEventSequence*, gpointer p) {
                                             auto* self = static_cast<TextEditor*>(p);
                                             self->currentWrapWidth = self->textElement->getWrap();
                                             self->layoutStatus = LayoutStatus::NEEDS_PARAMETERS_UPDATE;
                                             self->repaintEditor(true);
                                         }),
                                         this));
        // Move both icons when scrolling/zooming
        auto cb = G_CALLBACK(+[](GtkAdjustment*, gpointer p) { static_cast<TextEditor*>(p)->updateDraggableIcons(); });
        auto* hadj = G_OBJECT(gtk_scrollable_get_hadjustment(GTK_SCROLLABLE(xournalWidget)));
        icon->addSignal(hadj, g_signal_connect(hadj, "value-changed", cb, this));
        icon->addSignal(hadj, g_signal_connect(hadj, "changed", cb, this));
        auto* vadj = G_OBJECT(gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(xournalWidget)));
        icon->addSignal(vadj, g_signal_connect(vadj, "value-changed", cb, this));
        icon->addSignal(vadj, g_signal_connect(vadj, "changed", cb, this));
        return icon;
    }();
}

TextEditor::~TextEditor() {
    // Any clipboard read still in flight must not touch this editor anymore
    g_cancellable_cancel(this->pasteCancellable.get());

    this->commitImContext();
    setIMFocus(false);
    gtk_im_context_set_client_widget(this->imContext.get(), nullptr);

    this->xournalWidget = nullptr;
    control->setCopyCutEnabled(false);

    this->contentsChanged(true);

    finalizeEdition();
    control->getDocument()->removeElementHolder(this);
    this->control->undoRedoChanged();
}

auto TextEditor::getHiddenElement() const -> const Element* {
    return this->labelShape ? static_cast<const Element*>(this->labelShape) : this->originalTextElement;
}

auto TextEditor::getHiddenElements() const -> xoj::view::HiddenElementsPtr {
    const Element* hidden = this->getHiddenElement();
    if (!hidden) {
        return nullptr;
    }
    using Set = xoj::view::HiddenElements::Set;
    // Of a shape, only the label is the editor's
    return std::make_shared<const xoj::view::HiddenElements>(this->labelShape ? Set{} : Set{hidden},
                                                             this->labelShape ? Set{hidden} : Set{});
}

auto TextEditor::getViewPool() const -> const std::shared_ptr<xoj::util::DispatchPool<xoj::view::TextEditionView>>& {
    return viewPool;
}

void TextEditor::onViewCreation() const {
    this->updateDraggableIcons();  // The icons are placed on the first view. The view must have been created for that
}

auto TextEditor::getTextElement() const -> Text* { return this->textElement.get(); }

auto TextEditor::getElementAfterClosing() -> Text* {
    this->commitImContext();
    this->updateTextElementContent();
    std::shared_lock lock(*this->control->getDocument());
    return keepsOriginal(*resolveOriginatingLayer()) ? this->originalTextElement : this->textElement.get();
}

auto TextEditor::keepsOriginal(const Layer& target) const -> bool {
    return this->originalTextElement && serialized(*this->textElement) == this->openedAs &&
           target.indexOf(this->originalTextElement) != Element::InvalidIndex;
}

auto TextEditor::resolveOriginatingLayer() const -> Layer* {
    if (this->layer) {
        for (const auto* l: this->page->getLayers()) {
            if (l == this->layer) {
                return this->layer;
            }
        }
    }
    return this->page->getSelectedLayer();
}

bool TextEditor::bufferEmpty() const { return gtk_text_buffer_get_char_count(this->buffer.get()) == 0; }

void TextEditor::replaceBufferContent(const std::string& text) {
    gtk_text_buffer_set_text(this->buffer.get(), text.c_str(), -1);
    this->applyModelStylesToBuffer();
    this->typing = {};

    GtkTextIter first = {nullptr};
    gtk_text_buffer_get_iter_at_offset(this->buffer.get(), &first, 0);
    gtk_text_buffer_place_cursor(this->buffer.get(), &first);
    this->layoutStatus = LayoutStatus::NEEDS_COMPLETE_UPDATE;
    this->cursorBox = computeCursorBox();
    this->updateFormattingActions();
}

auto TextEditor::captureTextEditState() const -> TextEditState {
    TextEditState state;
    state.text = this->textElement->getText();
    state.styleRuns = this->textElement->getStyleRuns();
    state.font = this->textElement->getFont();
    state.color = this->textElement->getColor();
    state.wrapWidth = this->textElement->getWrap();
    state.alignment = static_cast<int>(static_cast<TextAlignment::Value>(this->textElement->getAlign()));
    state.justify = this->textElement->getJustify();
    state.typing = this->typing;

    const GtkTextIter cursor = getIteratorAtCursor(this->buffer.get());
    GtkTextIter selectionBound;
    gtk_text_buffer_get_iter_at_mark(this->buffer.get(), &selectionBound,
                                     gtk_text_buffer_get_selection_bound(this->buffer.get()));
    state.cursorOffset = static_cast<size_t>(getByteOffsetOfIterator(cursor));
    state.selectionBoundOffset = static_cast<size_t>(getByteOffsetOfIterator(selectionBound));
    state.origin = this->textElement->getOrigin();
    return state;
}

void TextEditor::restoreTextEditState(const TextEditState& state) {
    this->restoringTextEditHistory = true;

    this->textElement->setText(state.text);
    this->textElement->setFont(state.font);
    this->textElement->setColor(state.color);
    this->textElement->setStyleRuns(state.styleRuns);
    this->textElement->setWrap(state.wrapWidth);
    this->currentWrapWidth = state.wrapWidth;
    this->textElement->setAlignment(TextAlignment(static_cast<TextAlignment::Value>(state.alignment)));
    this->textElement->setJustify(state.justify);
    const auto delta = state.origin - this->textElement->getOrigin();
    if (delta.x != 0.0 || delta.y != 0.0) {
        this->textElement->move(delta.x, delta.y);
    }

    gtk_text_buffer_set_text(this->buffer.get(), state.text.c_str(), -1);
    this->applyModelStylesToBuffer();
    this->typing = state.typing;
    // Font, wrap width, alignment and justification are parameters of the layout: take them all from the element
    this->layout = this->textElement->createPangoLayout();

    const auto clampOffset = [&state](size_t offset) { return static_cast<int>(std::min(offset, state.text.size())); };
    GtkTextIter cursor = getIteratorAtByteOffset(this->buffer.get(), clampOffset(state.cursorOffset));
    GtkTextIter selectionBound = getIteratorAtByteOffset(this->buffer.get(), clampOffset(state.selectionBoundOffset));
    gtk_text_buffer_select_range(this->buffer.get(), &cursor, &selectionBound);

    this->control->setCopyCutEnabled(gtk_text_buffer_get_has_selection(this->buffer.get()));
    this->layoutStatus = LayoutStatus::NEEDS_COMPLETE_UPDATE;
    this->computeVirtualCursorPosition();
    this->updateFormattingActions();
    this->repaintEditor(true);

    this->restoringTextEditHistory = false;
}

void TextEditor::initializeTextEditHistory() {
    this->textEditHistory.clear();
    this->textEditHistory.emplace_back(this->captureTextEditState());
    this->textEditHistoryIndex = 0;
    this->updateTextEditUndoActions();
}

void TextEditor::prepareTextEditHistory() {
    if (this->restoringTextEditHistory || this->textEditHistory.empty()) {
        return;
    }

    const auto current = this->captureTextEditState();
    auto& currentHistoryState = this->textEditHistory[this->textEditHistoryIndex];
    currentHistoryState.cursorOffset = current.cursorOffset;
    currentHistoryState.selectionBoundOffset = current.selectionBoundOffset;
}

void TextEditor::recordTextEditHistory() {
    if (this->restoringTextEditHistory || this->textEditHistory.empty() || this->textEditHistoryGroupDepth > 0) {
        return;
    }

    const auto current = this->captureTextEditState();
    const auto sameState = [](const TextEditState& lhs, const TextEditState& rhs) {
        return lhs.text == rhs.text && lhs.styleRuns == rhs.styleRuns && lhs.font == rhs.font &&
               lhs.color == rhs.color && lhs.wrapWidth == rhs.wrapWidth && lhs.alignment == rhs.alignment &&
               lhs.justify == rhs.justify && lhs.typing == rhs.typing && lhs.cursorOffset == rhs.cursorOffset &&
               lhs.selectionBoundOffset == rhs.selectionBoundOffset && lhs.origin == rhs.origin;
    };

    if (sameState(this->textEditHistory[this->textEditHistoryIndex], current)) {
        this->updateTextEditUndoActions();
        return;
    }

    if (this->textEditHistoryIndex + 1 < this->textEditHistory.size()) {
        this->textEditHistory.erase(
                this->textEditHistory.begin() + static_cast<std::ptrdiff_t>(this->textEditHistoryIndex + 1),
                this->textEditHistory.end());
    }

    this->textEditHistory.emplace_back(current);
    this->textEditHistoryIndex = this->textEditHistory.size() - 1;

    if (this->textEditHistory.size() > MAX_TEXT_EDIT_HISTORY) {
        const auto removeCount = this->textEditHistory.size() - MAX_TEXT_EDIT_HISTORY;
        this->textEditHistory.erase(this->textEditHistory.begin(),
                                    this->textEditHistory.begin() + static_cast<std::ptrdiff_t>(removeCount));
        this->textEditHistoryIndex -= removeCount;
    }

    this->updateTextEditUndoActions();
    this->noteUncommittedWork();
}

void TextEditor::beginTextEditHistoryGroup() {
    this->prepareTextEditHistory();
    ++this->textEditHistoryGroupDepth;
}

void TextEditor::endTextEditHistoryGroup() {
    if (this->textEditHistoryGroupDepth == 0) {
        return;
    }

    --this->textEditHistoryGroupDepth;
    if (this->textEditHistoryGroupDepth == 0) {
        this->recordTextEditHistory();
    }
}

void TextEditor::updateTextEditUndoActions() const {
    auto* undoRedo = this->control->getUndoRedoHandler();
    auto* actionDb = this->control->getActionDatabase();
    actionDb->enableAction(Action::UNDO, undoRedo->canUndo() || this->canUndoTextEdit());
    actionDb->enableAction(Action::REDO, undoRedo->canRedo() || this->canRedoTextEdit());
}

auto TextEditor::canUndoTextEdit() const -> bool {
    return !this->textEditHistory.empty() && this->textEditHistoryIndex > 0;
}

auto TextEditor::canRedoTextEdit() const -> bool {
    return !this->textEditHistory.empty() && this->textEditHistoryIndex + 1 < this->textEditHistory.size();
}

auto TextEditor::undoTextEdit() -> bool {
    if (!this->canUndoTextEdit()) {
        return false;
    }

    --this->textEditHistoryIndex;
    this->restoreTextEditState(this->textEditHistory[this->textEditHistoryIndex]);
    this->updateTextEditUndoActions();
    this->noteUncommittedWork();
    return true;
}

auto TextEditor::redoTextEdit() -> bool {
    if (!this->canRedoTextEdit()) {
        return false;
    }

    ++this->textEditHistoryIndex;
    this->restoreTextEditState(this->textEditHistory[this->textEditHistoryIndex]);
    this->updateTextEditUndoActions();
    this->noteUncommittedWork();
    return true;
}

GtkTextTag* TextEditor::getFontTag(const XojFont& font) {
    const std::string key = font.asString();
    if (const auto it = this->fontTags.find(key); it != this->fontTags.end()) {
        return it->second;
    }

    GtkTextTag* tag = gtk_text_buffer_create_tag(this->buffer.get(), nullptr, "font", key.c_str(), nullptr);
    xoj_assert(tag != nullptr);
    g_object_set_qdata_full(
            G_OBJECT(tag), fontTagQuark(), new XojFont(font), +[](gpointer p) { delete static_cast<XojFont*>(p); });
    this->fontTags.emplace(key, tag);
    return tag;
}

GtkTextTag* TextEditor::getColorTag(Color color) {
    const auto key = static_cast<uint32_t>(color);
    if (const auto it = this->colorTags.find(key); it != this->colorTags.end()) {
        return it->second;
    }

    const auto rgba = Util::argb_to_GdkRGBA(color);
    GtkTextTag* tag = gtk_text_buffer_create_tag(this->buffer.get(), nullptr, "foreground-rgba", &rgba, nullptr);
    xoj_assert(tag != nullptr);
    setTagValue(tag, colorTagQuark(), color);
    this->colorTags.emplace(key, tag);
    return tag;
}

GtkTextTag* TextEditor::getHighlightTag(Color highlight) {
    const auto key = static_cast<uint32_t>(highlight);
    if (const auto it = this->highlightTags.find(key); it != this->highlightTags.end()) {
        return it->second;
    }

    const auto rgba = Util::argb_to_GdkRGBA(highlight);
    GtkTextTag* tag = gtk_text_buffer_create_tag(this->buffer.get(), nullptr, "background-rgba", &rgba, nullptr);
    xoj_assert(tag != nullptr);
    setTagValue(tag, highlightTagQuark(), highlight);
    this->highlightTags.emplace(key, tag);
    return tag;
}

GtkTextTag* TextEditor::getLinkTag(const LinkTargetPtr& link) {
    const std::string key = link->toClipboardText();
    if (const auto it = this->linkTags.find(key); it != this->linkTags.end()) {
        return it->second;
    }

    GtkTextTag* tag = gtk_text_buffer_create_tag(this->buffer.get(), nullptr, nullptr);
    xoj_assert(tag != nullptr);
    setTagValue(tag, linkTagQuark(), link);
    this->linkTags.emplace(key, tag);
    return tag;
}

GtkTextTag* TextEditor::getAttributeTag(uint32_t attributes, const XojFont& font) {
    const auto key = std::to_string(attributes) + ":" + font.asString();
    if (const auto it = this->attributeTags.find(key); it != this->attributeTags.end()) {
        return it->second;
    }

    auto* tag = gtk_text_buffer_create_tag(
            this->buffer.get(), nullptr, "underline",
            attributes & Text::UNDERLINE ? PANGO_UNDERLINE_SINGLE : PANGO_UNDERLINE_NONE, "strikethrough",
            static_cast<gboolean>((attributes & Text::STRIKETHROUGH) != 0), "rise",
            static_cast<int>(Text::scriptRise(attributes, font.getSize()) * PANGO_SCALE), "scale",
            attributes & (Text::SUPERSCRIPT | Text::SUBSCRIPT) ? 0.75 : 1.0, nullptr);
    g_object_set_qdata(G_OBJECT(tag), attrTagQuark(), GUINT_TO_POINTER(attributes + 1));
    this->attributeTags.emplace(key, tag);
    return tag;
}

auto TextEditor::getAttributesAtIterator(const GtkTextIter& iter) const -> uint32_t {
    GtkTextIter lookup = iter;
    if (gtk_text_iter_is_end(&lookup) && !gtk_text_iter_is_start(&lookup)) {
        gtk_text_iter_backward_char(&lookup);
    }

    uint32_t attributes = 0;
    GSList* tags = gtk_text_iter_get_tags(&lookup);
    for (GSList* item = tags; item != nullptr; item = item->next) {
        auto* tag = GTK_TEXT_TAG(item->data);
        if (auto* raw = g_object_get_qdata(G_OBJECT(tag), attrTagQuark())) {
            attributes |= static_cast<uint32_t>(GPOINTER_TO_UINT(raw) - 1);
            continue;
        }
        if (g_object_get_qdata(G_OBJECT(tag), fontTagQuark()) || g_object_get_qdata(G_OBJECT(tag), colorTagQuark())) {
            continue;
        }
        // Also accept GTK rich-text clipboard tags, which do not carry our marker.
        gboolean underlineSet = false;
        gboolean strikeSet = false;
        gboolean riseSet = false;
        PangoUnderline underline = PANGO_UNDERLINE_NONE;
        gboolean strike = false;
        int rise = 0;
        g_object_get(tag, "underline-set", &underlineSet, "underline", &underline, "strikethrough-set", &strikeSet,
                     "strikethrough", &strike, "rise-set", &riseSet, "rise", &rise, nullptr);
        if (underlineSet) {
            attributes = Text::withAttribute(attributes, Text::UNDERLINE, underline != PANGO_UNDERLINE_NONE);
        }
        if (strikeSet) {
            attributes = Text::withAttribute(attributes, Text::STRIKETHROUGH, strike);
        }
        if (riseSet) {
            attributes &= ~(Text::SUPERSCRIPT | Text::SUBSCRIPT);
            if (rise != 0) {
                attributes |= rise > 0 ? Text::SUPERSCRIPT : Text::SUBSCRIPT;
            }
        }
    }
    g_slist_free(tags);
    return attributes;
}

auto TextEditor::currentAttribute(Text::InlineAttribute attribute) const -> bool {
    GtkTextIter start;
    GtkTextIter end;
    if (!gtk_text_buffer_get_selection_bounds(this->buffer.get(), &start, &end)) {
        return (this->getTypingStyle().attributes & attribute) != 0;
    }

    GtkTextIter iter = start;
    while (gtk_text_iter_compare(&iter, &end) < 0) {
        if (!(this->getAttributesAtIterator(iter) & attribute)) {
            return false;
        }
        if (!gtk_text_iter_forward_to_tag_toggle(&iter, nullptr)) {
            break;
        }
    }
    return true;
}

void TextEditor::setAttribute(Text::InlineAttribute attribute, bool enabled) {
    this->prepareTextEditHistory();

    size_t start = 0;
    size_t end = 0;
    if (getSelectionByteRange(start, end)) {
        formatSelection([&](size_t selectionStart, size_t selectionEnd) {
            this->textElement->setAttribute(selectionStart, selectionEnd, attribute, enabled);
        });
        return;
    }

    this->typing.attributes = Text::withAttribute(this->getTypingStyle().attributes, attribute, enabled);
    this->updateFormattingActions();
    this->recordTextEditHistory();
}

void TextEditor::setHighlight(std::optional<Color> highlight) {
    this->prepareTextEditHistory();

    size_t start = 0;
    size_t end = 0;
    if (getSelectionByteRange(start, end)) {
        formatSelection([&](size_t selectionStart, size_t selectionEnd) {
            this->textElement->setHighlightRange(selectionStart, selectionEnd, highlight);
        });
        return;
    }

    this->typing.highlight = highlight;
    this->updateFormattingActions();
    this->recordTextEditHistory();
}

void TextEditor::setHighlighted(bool highlighted) {
    setHighlight(highlighted ? std::optional(this->control->getToolHandler()->getTextHighlightColor()) : std::nullopt);
}

void TextEditor::setLink(size_t start, size_t end, const LinkTargetPtr& link) {
    // The popover that chose the link may be older than the text
    end = std::min(end, this->textElement->getText().size());
    if (start < end) {
        formatRange(start, end, [&](size_t from, size_t to) { this->textElement->setLinkRange(from, to, link); });
    }
}

void TextEditor::editLink() { this->control->editLink(); }

auto TextEditor::getWordsToLink() const -> std::optional<WordsToLink> {
    size_t start = 0;
    size_t end = 0;
    if (!getSelectionByteRange(start, end)) {
        const auto cursor = static_cast<size_t>(getByteOffsetOfCursor(this->buffer.get()));
        if (const auto link = this->textElement->getLinkRangeAt(cursor)) {
            std::tie(start, end) = *link;
        } else if (GtkTextIter from, to; getWordAtCursor(from, to)) {
            start = static_cast<size_t>(getByteOffsetOfIterator(from));
            end = static_cast<size_t>(getByteOffsetOfIterator(to));
        } else {
            return std::nullopt;
        }
    }
    return WordsToLink{start, end, this->textElement->getCommonLink(start, end)};
}

auto TextEditor::getBoundsOf(const WordsToLink& words) const -> Range {
    return xoj::view::UnderlineLook(xoj::view::linesOfWords(this->textElement->getTransformation(),
                                                            this->getUpToDateLayout(), words.start, words.end))
            .bounds(this->control->getZoomControl()->getZoom());
}

void TextEditor::toggleHighlight() { setHighlighted(!isCurrentHighlighted()); }

auto TextEditor::getFontAtIterator(const GtkTextIter& iter) const -> XojFont {
    GtkTextIter lookup = iter;
    if (gtk_text_iter_is_end(&lookup) && !gtk_text_iter_is_start(&lookup)) {
        gtk_text_iter_backward_char(&lookup);
    }

    XojFont result = this->textElement->getFont();
    GSList* tags = gtk_text_iter_get_tags(&lookup);
    for (GSList* item = tags; item != nullptr; item = item->next) {
        auto* tag = GTK_TEXT_TAG(item->data);
        if (const auto* font = static_cast<const XojFont*>(g_object_get_qdata(G_OBJECT(tag), fontTagQuark()))) {
            result = *font;
            continue;
        }
        if (g_object_get_qdata(G_OBJECT(tag), colorTagQuark()) || g_object_get_qdata(G_OBJECT(tag), attrTagQuark())) {
            continue;
        }

        PangoFontDescription* tagDescription = nullptr;
        g_object_get(tag, "font-desc", &tagDescription, nullptr);
        const bool hasFont = tagDescription && pango_font_description_get_set_fields(tagDescription) != 0;
        if (tagDescription) {
            pango_font_description_free(tagDescription);
        }
        if (hasFont) {
            gchar* fontDescription = nullptr;
            g_object_get(tag, "font", &fontDescription, nullptr);
            if (fontDescription != nullptr) {
                XojFont tagFont(fontDescription);
                if (!tagFont.getName().empty() && std::isfinite(tagFont.getSize()) && tagFont.getSize() > 0) {
                    result = std::move(tagFont);
                }
                g_free(fontDescription);
            }
        }
    }
    g_slist_free(tags);
    return result;
}

auto TextEditor::getColorAtIterator(const GtkTextIter& iter) const -> std::optional<Color> {
    return tagValueAt<Color>(iter, colorTagQuark());
}

auto TextEditor::getHighlightAtIterator(const GtkTextIter& iter) const -> std::optional<Color> {
    return tagValueAt<Color>(iter, highlightTagQuark());
}

auto TextEditor::getLinkAtIterator(const GtkTextIter& iter) const -> LinkTargetPtr {
    return tagValueAt<LinkTargetPtr>(iter, linkTagQuark()).value_or(nullptr);
}

void TextEditor::clearFontTags() {
    GtkTextIter start;
    GtkTextIter end;
    gtk_text_buffer_get_bounds(this->buffer.get(), &start, &end);
    gtk_text_buffer_remove_all_tags(this->buffer.get(), &start, &end);
}

void TextEditor::applyModelStylesToBuffer() {
    this->clearFontTags();

    for (const auto& run: this->textElement->getStyleRuns()) {
        GtkTextIter start = getIteratorAtByteOffset(this->buffer.get(), static_cast<int>(run.start));
        GtkTextIter end = getIteratorAtByteOffset(this->buffer.get(), static_cast<int>(run.end));
        gtk_text_buffer_apply_tag(this->buffer.get(), this->getFontTag(run.font), &start, &end);
        if (run.color) {
            gtk_text_buffer_apply_tag(this->buffer.get(), this->getColorTag(*run.color), &start, &end);
        }
        if (run.highlight) {
            gtk_text_buffer_apply_tag(this->buffer.get(), this->getHighlightTag(*run.highlight), &start, &end);
        }
        if (run.link) {
            gtk_text_buffer_apply_tag(this->buffer.get(), this->getLinkTag(run.link), &start, &end);
        }
        if (run.attributes) {
            gtk_text_buffer_apply_tag(this->buffer.get(), this->getAttributeTag(run.attributes, run.font), &start,
                                      &end);
        }
    }
}

void TextEditor::TypingStyle::applyTo(Text::StyleRun& run) const {
    run.font = this->font.value_or(run.font);
    run.color = this->color ? this->color : run.color;
    run.attributes = this->attributes.value_or(run.attributes);
    run.highlight = this->highlight.value_or(run.highlight);
}

auto TextEditor::getStyleAtIterator(const GtkTextIter& iter) const -> Text::StyleRun {
    return {.font = getFontAtIterator(iter),
            .color = getColorAtIterator(iter),
            .attributes = getAttributesAtIterator(iter),
            .highlight = getHighlightAtIterator(iter),
            .link = getLinkAtIterator(iter)};
}

auto TextEditor::getTypingStyle() const -> Text::StyleRun {
    auto style = getStyleAtIterator(getIteratorAtCursor(this->buffer.get()));
    this->typing.applyTo(style);
    return style;
}

void TextEditor::applyTypingStyle(size_t start, size_t end) {
    if (this->typing == TypingStyle{} || start >= end) {
        return;
    }

    GtkTextIter begin = getIteratorAtByteOffset(this->buffer.get(), static_cast<int>(start));
    GtkTextIter finish = getIteratorAtByteOffset(this->buffer.get(), static_cast<int>(end));
    const auto apply = [&](GtkTextTag* tag) { gtk_text_buffer_apply_tag(this->buffer.get(), tag, &begin, &finish); };
    // Inherited tags go away as well: disabling a style must affect newly typed text.
    const auto removeAll = [&](const auto& tags) {
        for (const auto& [key, tag]: tags) {
            gtk_text_buffer_remove_tag(this->buffer.get(), tag, &begin, &finish);
        }
    };
    // Of two font tags the one made later wins, whatever was chosen last: only one may be on the new text
    if (this->typing.font) {
        removeAll(this->fontTags);
        apply(this->getFontTag(*this->typing.font));
    }
    if (this->typing.color) {
        removeAll(this->colorTags);
        apply(this->getColorTag(*this->typing.color));
    }
    if (this->typing.highlight) {
        removeAll(this->highlightTags);
        if (*this->typing.highlight) {
            apply(this->getHighlightTag(**this->typing.highlight));
        }
    }
    if (this->typing.attributes) {
        removeAll(this->attributeTags);
        apply(this->getAttributeTag(*this->typing.attributes,
                                    this->typing.font.value_or(this->getFontAtIterator(begin))));
    }
}

auto TextEditor::getSelectionByteRange(size_t& start, size_t& end) const -> bool {
    GtkTextIter selectionStart;
    GtkTextIter selectionEnd;
    if (!gtk_text_buffer_get_selection_bounds(this->buffer.get(), &selectionStart, &selectionEnd)) {
        return false;
    }

    // GtkTextIter line indexes are byte indexes, but computing the absolute
    // position by walking lines is easy to get wrong at an end iterator. The
    // selection is formatted infrequently, so use the exact UTF-8 slices here
    // and keep the faster iterator conversion for the per-character editor
    // synchronization path.
    GtkTextIter bufferStart;
    gtk_text_buffer_get_start_iter(this->buffer.get(), &bufferStart);
    const auto beforeSelection =
            xoj::util::OwnedCString::assumeOwnership(gtk_text_iter_get_slice(&bufferStart, &selectionStart));
    const auto selectedText =
            xoj::util::OwnedCString::assumeOwnership(gtk_text_iter_get_slice(&selectionStart, &selectionEnd));
    const auto byteLength = [](const xoj::util::OwnedCString& text) -> size_t {
        return text.get() == nullptr ? 0 : std::strlen(text.get());
    };
    start = byteLength(beforeSelection);
    end = start + byteLength(selectedText);
    return start < end;
}

auto TextEditor::currentFontAttribute(bool bold) const -> bool {
    GtkTextIter start;
    GtkTextIter end;
    if (!gtk_text_buffer_get_selection_bounds(this->buffer.get(), &start, &end)) {
        const auto font = this->getTypingStyle().font;
        return bold ? Text::isBold(font) : Text::isItalic(font);
    }

    bool hasCharacters = false;
    bool allMatch = true;
    GtkTextIter iter = start;
    while (gtk_text_iter_compare(&iter, &end) < 0) {
        hasCharacters = true;
        const auto font = this->getFontAtIterator(iter);
        allMatch = allMatch && (bold ? Text::isBold(font) : Text::isItalic(font));
        if (!allMatch || !gtk_text_iter_forward_to_tag_toggle(&iter, nullptr)) {
            break;
        }
    }
    return hasCharacters && allMatch;
}

auto TextEditor::getFormatState() const -> FormatState {
    using Sample = Text::StyleRun;
    std::vector<Sample> samples;
    GtkTextIter start;
    GtkTextIter end;
    if (!gtk_text_buffer_get_selection_bounds(this->buffer.get(), &start, &end)) {
        samples.push_back(this->getTypingStyle());
    } else {
        GtkTextIter iter = start;
        while (gtk_text_iter_compare(&iter, &end) < 0) {
            samples.push_back(this->getStyleAtIterator(iter));
            if (!gtk_text_iter_forward_to_tag_toggle(&iter, nullptr)) {
                break;
            }
        }
    }

    FormatState state;
    state.fontFamily = xoj::stylebar::uniform(samples, [](const Sample& s) { return Text::familyOf(s.font); });
    state.fontSize = xoj::stylebar::uniform(samples, [](const Sample& s) { return s.font.getSize(); });
    state.bold = xoj::stylebar::uniform(samples, [](const Sample& s) { return Text::isBold(s.font); });
    state.italic = xoj::stylebar::uniform(samples, [](const Sample& s) { return Text::isItalic(s.font); });
    const auto has = [&samples](Text::InlineAttribute attribute) {
        return xoj::stylebar::uniform(samples,
                                      [attribute](const Sample& s) { return (s.attributes & attribute) != 0; });
    };
    state.underline = has(Text::UNDERLINE);
    state.strikethrough = has(Text::STRIKETHROUGH);
    state.superscript = has(Text::SUPERSCRIPT);
    state.subscript = has(Text::SUBSCRIPT);
    state.color = xoj::stylebar::uniform(samples, [this](const Sample& s) {
        Color c = s.color.value_or(this->textElement->getColor());
        c.alpha = 0xff;
        return c;
    });
    state.highlight = xoj::stylebar::uniform(samples, [](const Sample& s) { return s.highlight; });
    const auto words = this->getWordsToLink();
    state.link = words ? words->current : LinkTargetPtr{};
    state.alignment = this->getCurrentAlignment();
    state.justify = this->getCurrentJustify();
    return state;
}

auto TextEditor::getCurrentFont() const -> XojFont {
    GtkTextIter start;
    GtkTextIter end;
    if (gtk_text_buffer_get_selection_bounds(this->buffer.get(), &start, &end)) {
        return this->getFontAtIterator(start);
    }
    return this->getTypingStyle().font;
}

auto TextEditor::getCurrentColor() const -> Color {
    GtkTextIter start;
    GtkTextIter end;
    Color color = this->textElement->getColor();
    if (gtk_text_buffer_get_selection_bounds(this->buffer.get(), &start, &end)) {
        color = this->getColorAtIterator(start).value_or(color);
    } else {
        color = this->getTypingStyle().color.value_or(color);
    }
    color.alpha = 0xff;
    return color;
}

auto TextEditor::isCurrentBold() const -> bool { return this->currentFontAttribute(true); }

auto TextEditor::isCurrentItalic() const -> bool { return this->currentFontAttribute(false); }

auto TextEditor::isCurrentAttribute(Text::InlineAttribute attribute) const -> bool {
    return this->currentAttribute(attribute);
}

auto TextEditor::isCurrentHighlighted() const -> bool {
    GtkTextIter start;
    GtkTextIter end;
    if (!gtk_text_buffer_get_selection_bounds(this->buffer.get(), &start, &end)) {
        return this->getTypingStyle().highlight.has_value();
    }
    const auto first = this->getHighlightAtIterator(start);
    for (GtkTextIter iter = start;
         first && gtk_text_iter_forward_to_tag_toggle(&iter, nullptr) && gtk_text_iter_compare(&iter, &end) < 0;) {
        if (this->getHighlightAtIterator(iter) != first) {
            return false;
        }
    }
    return first.has_value();
}

auto TextEditor::getCurrentAlignment() const -> TextAlignment::Value {
    return static_cast<TextAlignment::Value>(this->textElement->getAlign());
}

auto TextEditor::getCurrentJustify() const -> bool { return this->textElement->getJustify(); }

auto TextEditor::isLinearLabel() const -> bool { return this->labelShape && !this->labelShape->isClosed(); }

void TextEditor::notifyStyleBar() const {
    if (this->control) {
        if (auto* styleBar = this->control->getStyleBarController()) {
            styleBar->notifyChanged();
        }
    }
}

void TextEditor::updateFormattingActions() const {
    auto* db = this->control->getActionDatabase();
    // Smart Select also opens this editor without switching the active tool.
    for (auto action: {Action::TEXT_BOLD, Action::TEXT_ITALIC, Action::TEXT_UNDERLINE, Action::TEXT_STRIKETHROUGH,
                       Action::TEXT_SUPERSCRIPT, Action::TEXT_SUBSCRIPT, Action::TEXT_HIGHLIGHT, Action::EDIT_LINK}) {
        db->enableAction(action, true);
    }
    db->setActionState(Action::TEXT_BOLD, this->currentFontAttribute(true));
    db->setActionState(Action::TEXT_ITALIC, this->currentFontAttribute(false));
    db->setActionState(Action::TEXT_UNDERLINE, this->currentAttribute(Text::UNDERLINE));
    db->setActionState(Action::TEXT_STRIKETHROUGH, this->currentAttribute(Text::STRIKETHROUGH));
    db->setActionState(Action::TEXT_SUPERSCRIPT, this->currentAttribute(Text::SUPERSCRIPT));
    db->setActionState(Action::TEXT_SUBSCRIPT, this->currentAttribute(Text::SUBSCRIPT));
    db->setActionState(Action::TEXT_HIGHLIGHT, this->isCurrentHighlighted());
    this->notifyStyleBar();
}

void TextEditor::formatSelection(const std::function<void(size_t, size_t)>& formatter) {
    size_t start = 0;
    size_t end = 0;
    if (getSelectionByteRange(start, end)) {
        formatRange(start, end, formatter);
    }
}

void TextEditor::formatRange(size_t start, size_t end, const std::function<void(size_t, size_t)>& formatter) {
    this->prepareTextEditHistory();
    this->updateTextElementContent();
    formatter(start, end);
    this->applyModelStylesToBuffer();
    this->typing = {.color = this->typing.color};  // setColor() has just chosen it, also for the text typed next
    this->updateFormattingActions();
    this->layoutStatus = LayoutStatus::NEEDS_COMPLETE_UPDATE;
    this->repaintEditor(true);
    this->recordTextEditHistory();
}

void TextEditor::setColor(Color color) {
    this->prepareTextEditHistory();

    size_t start = 0;
    size_t end = 0;
    if (getSelectionByteRange(start, end)) {
        this->typing.color = color;
        formatSelection([&](size_t selectionStart, size_t selectionEnd) {
            this->textElement->setColorRange(selectionStart, selectionEnd, color);
        });
        return;
    }

    this->updateTextElementContent();
    this->textElement->setColor(color);
    this->applyModelStylesToBuffer();
    this->typing.color.reset();
    repaintEditor(false);
    this->recordTextEditHistory();
    this->notifyStyleBar();
}

void TextEditor::setFont(XojFont font) {
    this->prepareTextEditHistory();

    size_t start = 0;
    size_t end = 0;
    if (getSelectionByteRange(start, end)) {
        formatSelection([&](size_t selectionStart, size_t selectionEnd) {
            this->textElement->setFontRange(selectionStart, selectionEnd, font);
        });
        return;
    }

    this->textElement->setFont(font);
    this->typing.font = std::move(font);
    this->applyModelStylesToBuffer();
    this->updateFormattingActions();
    afterFontChange();
    this->recordTextEditHistory();
}

void TextEditor::setFontFamily(const std::string& family) {
    if (family.empty()) {
        return;
    }
    this->prepareTextEditHistory();

    size_t start = 0;
    size_t end = 0;
    if (getSelectionByteRange(start, end)) {
        formatSelection([&](size_t selectionStart, size_t selectionEnd) {
            this->textElement->setFontFamily(selectionStart, selectionEnd, family);
        });
        return;
    }

    // No selection: the whole text box, like the font button
    this->updateTextElementContent();
    this->textElement->setFont(Text::withFamily(this->textElement->getFont(), family));
    this->textElement->setFontFamily(0, this->textElement->getText().size(), family);
    this->applyModelStylesToBuffer();
    if (this->typing.font) {  // What was chosen besides the family still holds
        this->typing.font = Text::withFamily(*this->typing.font, family);
    }
    this->updateFormattingActions();
    afterFontChange();
    this->recordTextEditHistory();
}

void TextEditor::setBold(bool bold) {
    this->prepareTextEditHistory();

    size_t start = 0;
    size_t end = 0;
    if (getSelectionByteRange(start, end)) {
        formatSelection([&](size_t selectionStart, size_t selectionEnd) {
            this->textElement->setBold(selectionStart, selectionEnd, bold);
        });
        return;
    }

    this->typing.font = Text::withBold(this->getTypingStyle().font, bold);
    this->updateFormattingActions();
    this->recordTextEditHistory();
}

void TextEditor::setItalic(bool italic) {
    this->prepareTextEditHistory();

    size_t start = 0;
    size_t end = 0;
    if (getSelectionByteRange(start, end)) {
        formatSelection([&](size_t selectionStart, size_t selectionEnd) {
            this->textElement->setItalic(selectionStart, selectionEnd, italic);
        });
        return;
    }

    this->typing.font = Text::withItalic(this->getTypingStyle().font, italic);
    this->updateFormattingActions();
    this->recordTextEditHistory();
}

void TextEditor::setFontSize(double size) {
    if (!std::isfinite(size) || size <= 0) {
        return;
    }

    this->prepareTextEditHistory();

    size_t start = 0;
    size_t end = 0;
    if (getSelectionByteRange(start, end)) {
        formatSelection([&](size_t selectionStart, size_t selectionEnd) {
            this->textElement->setFontSize(selectionStart, selectionEnd, size);
        });
        return;
    }

    this->typing.font = Text::withSize(this->getTypingStyle().font, size);
    this->updateFormattingActions();
    this->recordTextEditHistory();
}

void TextEditor::adjustFontSize(double delta) {
    if (!std::isfinite(delta)) {
        return;
    }

    this->prepareTextEditHistory();

    size_t start = 0;
    size_t end = 0;
    if (getSelectionByteRange(start, end)) {
        formatSelection([&](size_t selectionStart, size_t selectionEnd) {
            this->textElement->adjustFontSize(selectionStart, selectionEnd, delta);
        });
        return;
    }

    const auto currentFont = this->getTypingStyle().font;
    this->typing.font = Text::withSize(currentFont, std::max(1.0, currentFont.getSize() + delta));
    this->updateFormattingActions();
    this->recordTextEditHistory();
}

void TextEditor::setAlignment(TextAlignment al) {
    this->prepareTextEditHistory();
    this->textElement->setAlignment(al);
    this->layoutStatus = LayoutStatus::NEEDS_PARAMETERS_UPDATE;
    repaintEditor(true);  // The size may change if the text overflows
    this->recordTextEditHistory();
    this->notifyStyleBar();
}

void TextEditor::setJustify(bool justify) {
    this->prepareTextEditHistory();
    this->textElement->setJustify(justify);
    this->layoutStatus = LayoutStatus::NEEDS_PARAMETERS_UPDATE;
    repaintEditor(true);
    this->recordTextEditHistory();
    this->notifyStyleBar();
}

void TextEditor::setAlignmentAndJustify(TextAlignment al, bool justify) {
    this->beginTextEditHistoryGroup();
    this->textElement->setAlignment(al);
    this->textElement->setJustify(justify);
    this->layoutStatus = LayoutStatus::NEEDS_PARAMETERS_UPDATE;
    repaintEditor(true);
    this->endTextEditHistoryGroup();
    this->notifyStyleBar();
}

void TextEditor::afterFontChange() {
    this->textElement->updatePangoFont(this->layout.get());
    this->layoutStatus = LayoutStatus::NEEDS_COMPLETE_UPDATE;
    this->computeVirtualCursorPosition();
    this->repaintEditor();
}

void TextEditor::iMCommitCallback(GtkIMContext* context, const gchar* str, TextEditor* te) {
    te->beginTextEditHistoryGroup();
    gtk_text_buffer_begin_user_action(te->buffer.get());

    bool hadSelection = gtk_text_buffer_get_has_selection(te->buffer.get());
    if (hadSelection) {
        gtk_text_buffer_delete_selection(te->buffer.get(), true, true);
        te->control->setCopyCutEnabled(false);
    }

    const size_t insertionStart = static_cast<size_t>(getByteOffsetOfCursor(te->buffer.get()));
    bool inserted = false;

    if (!strcmp(str, "\n")) {
        if (!gtk_text_buffer_insert_interactive_at_cursor(te->buffer.get(), "\n", 1, true)) {
            gtk_widget_error_bell(te->xournalWidget);
        } else {
            inserted = true;
        }
    } else {
        if (!hadSelection && te->cursorOverwrite) {
            auto insert = getIteratorAtCursor(te->buffer.get());
            if (!gtk_text_iter_ends_line(&insert)) {
                te->deleteFromCursor(GTK_DELETE_CHARS, 1);
            }
        }

        if (!gtk_text_buffer_insert_interactive_at_cursor(te->buffer.get(), str, -1, true)) {
            gtk_widget_error_bell(te->xournalWidget);
        } else {
            inserted = true;
        }
    }

    if (inserted) {
        te->applyTypingStyle(insertionStart, insertionStart + strlen(str));
    }

    gtk_text_buffer_end_user_action(te->buffer.get());
    te->contentsChanged();
    te->endTextEditHistoryGroup();
    te->repaintEditor();
}

void TextEditor::iMPreeditChangedCallback(GtkIMContext* context, TextEditor* te) {
    xoj::util::OwnedCString str;
    gint cursor_pos = 0;
    GtkTextIter iter = getIteratorAtCursor(te->buffer.get());

    {
        PangoAttrList* attrs = nullptr;
        gtk_im_context_get_preedit_string(context, str.contentReplacer(), &attrs, &cursor_pos);
        if (attrs == nullptr) {
            attrs = pango_attr_list_new();
        }
        te->preeditAttrList.reset(attrs, xoj::util::adopt);
    }

    if (str && str[0] && !gtk_text_iter_can_insert(&iter, true)) {
        /*
         * Keypress events are passed to input method even if cursor position is
         * not editable; so beep here if it's multi-key input sequence, input
         * method will be reset in key-press-event handler.
         */
        gtk_widget_error_bell(te->xournalWidget);
        return;
    }

    te->preeditString = std::move(str);
    te->preeditCursor = cursor_pos;
    if (te->preeditString && te->preeditString[0] != '\0') {
        te->needImReset = true;
    }
    te->layoutStatus = LayoutStatus::NEEDS_COMPLETE_UPDATE;
    te->computeVirtualCursorPosition();
    te->repaintEditor();
}

auto TextEditor::iMRetrieveSurroundingCallback(GtkIMContext* context, TextEditor* te) -> bool {
    GtkTextIter start = getIteratorAtCursor(te->buffer.get());
    GtkTextIter end = start;

    gint pos = gtk_text_iter_get_line_index(&start);
    gtk_text_iter_set_line_offset(&start, 0);
    if (!gtk_text_iter_ends_line(&end)) {  // at a line end, forward_to_line_end() goes to the end of the next line
        gtk_text_iter_forward_to_line_end(&end);
    }

    auto text = xoj::util::OwnedCString::assumeOwnership(gtk_text_iter_get_slice(&start, &end));
    GtkTextIter anchorIter = start;
    gtk_text_buffer_get_iter_at_mark(te->buffer.get(), &anchorIter,
                                     gtk_text_buffer_get_selection_bound(te->buffer.get()));
    gint anchorPos = pos;
    if (gtk_text_iter_get_line(&anchorIter) == gtk_text_iter_get_line(&start)) {
        anchorPos = gtk_text_iter_get_line_index(&anchorIter);
    } else if (gtk_text_iter_compare(&anchorIter, &start) < 0) {
        anchorPos = 0;
    } else {
        anchorPos = gtk_text_iter_get_line_index(&end);
    }
    gtk_im_context_set_surrounding_with_selection(context, text.get(), -1, pos, anchorPos);

    return true;
}

auto TextEditor::imDeleteSurroundingCallback(GtkIMContext* context, gint offset, gint n_chars, TextEditor* te) -> bool {
    te->prepareTextEditHistory();
    GtkTextIter start = getIteratorAtCursor(te->buffer.get());
    GtkTextIter end = start;

    gtk_text_iter_forward_chars(&start, offset);
    gtk_text_iter_forward_chars(&end, offset + n_chars);

    gtk_text_buffer_delete_interactive(te->buffer.get(), &start, &end, true);

    te->contentsChanged();
    te->repaintEditor();

    return true;
}

auto TextEditor::shortcuts() -> std::vector<Shortcut> {
    std::vector<Shortcut> list;
    for (const auto& command: KeyBindings::commands()) {
        list.push_back({command.label, _(command.description)});
    }
    return list;
}

auto TextEditor::shortcut(Command command) -> Shortcut {
    const auto& commands = KeyBindings::commands();
    const auto it = std::find_if(commands.begin(), commands.end(), [&](const auto& c) { return c.id == command; });
    xoj_assert(it != commands.end());
    return {it->label, _(it->description)};
}

auto TextEditor::onKeyPressEvent(const KeyEvent& event) -> bool {

    // IME needs to handle the input first so the candidate window works correctly
    if (event.sourceEvent && gtk_im_context_filter_keypress(this->imContext.get(), event.sourceEvent)) {
        this->needImReset = true;

        GtkTextIter iter = getIteratorAtCursor(this->buffer.get());
        bool canInsert = gtk_text_iter_can_insert(&iter, true);

        if (canInsert) {
            control->getCursor()->setInvisible(true);
        } else {
            this->resetImContext();
        }
        return true;
    }

    return keyBindings.processEvent(this, event);
}

auto TextEditor::onKeyReleaseEvent(const KeyEvent& event) -> bool {
    GtkTextIter iter = getIteratorAtCursor(this->buffer.get());

    if (event.sourceEvent && gtk_text_iter_can_insert(&iter, true) &&
        gtk_im_context_filter_keypress(this->imContext.get(), event.sourceEvent)) {
        this->needImReset = true;
        return true;
    }
    return false;
}

void TextEditor::setIMFocus(bool focused) {
    if (std::exchange(this->imFocused, focused) == focused) {
        return;
    }
    if (focused) {
        gtk_im_context_focus_in(this->imContext.get());
    } else {
        gtk_im_context_focus_out(this->imContext.get());
    }
}

void TextEditor::toggleOverwrite() {
    this->cursorOverwrite = !this->cursorOverwrite;
    repaintCursorAfterChange();
}

/**
 * I know it's a bit rough and duplicated
 * Improve that later on...
 */
void TextEditor::decreaseFontSize() { adjustFontSize(-1); }

void TextEditor::increaseFontSize() { adjustFontSize(1); }

void TextEditor::toggleBoldFace() { setBold(!currentFontAttribute(true)); }

void TextEditor::toggleItalicFace() { setItalic(!currentFontAttribute(false)); }

auto TextEditor::getWordAtCursor(GtkTextIter& start, GtkTextIter& end) const -> bool {
    auto currentPos = getIteratorAtCursor(this->buffer.get());
    if (!gtk_text_iter_inside_word(&currentPos)) {
        // A cursor at the buffer end is not considered "inside" the
        // preceding word by GTK, although it is a valid double-click
        // position for the word immediately before it.
        auto previousPos = currentPos;
        if (!gtk_text_iter_backward_char(&previousPos) || !gtk_text_iter_inside_word(&previousPos)) {
            return false;
        }
        currentPos = previousPos;
    }

    start = currentPos;
    end = currentPos;
    if (!gtk_text_iter_starts_word(&start)) {
        gtk_text_iter_backward_word_start(&start);
    }
    gtk_text_iter_forward_word_end(&end);
    return true;
}

void TextEditor::selectAtCursor(TextEditor::SelectType ty) {
    this->resetImContext();
    const auto searchFlag = GTK_TEXT_SEARCH_TEXT_ONLY;  // To be used to find double newlines

    // Start from the insertion mark rather than from the current selection
    // bounds.  The latter are not useful for a collapsed selection and, more
    // importantly, can leave the end iterator one character short when a
    // double-click lands at the end of a word.
    GtkTextIter startPos = getIteratorAtCursor(this->buffer.get());
    GtkTextIter endPos = startPos;

    switch (ty) {
        case TextEditor::SelectType::WORD: {
            if (!getWordAtCursor(startPos, endPos)) {
                // Do nothing if the cursor is over whitespace.
                return;
            }
            break;
        }
        case TextEditor::SelectType::PARAGRAPH:
            gtk_text_buffer_get_selection_bounds(this->buffer.get(), &startPos, &endPos);
            // Note that a GTK "paragraph" is a line, so there's no nice one-liner.
            // We define a paragraph as text separated by double newlines.
            while (!gtk_text_iter_is_start(&startPos)) {
                // There's no GTK function to go to line start, so do it manually.
                while (!gtk_text_iter_starts_line(&startPos)) {
                    if (!gtk_text_iter_backward_word_start(&startPos)) {
                        break;
                    }
                }
                // Check for paragraph start
                GtkTextIter searchPos = startPos;
                gtk_text_iter_backward_chars(&searchPos, 2);
                if (gtk_text_iter_backward_search(&startPos, "\n\n", searchFlag, nullptr, nullptr, &searchPos)) {
                    break;
                }
                gtk_text_iter_backward_line(&startPos);
            }
            while (!gtk_text_iter_ends_line(&endPos)) {
                gtk_text_iter_forward_to_line_end(&endPos);
                // Check for paragraph end
                GtkTextIter searchPos = endPos;
                gtk_text_iter_forward_chars(&searchPos, 2);
                if (gtk_text_iter_forward_search(&endPos, "\n\n", searchFlag, nullptr, nullptr, &searchPos)) {
                    break;
                }
                gtk_text_iter_forward_line(&endPos);
            }
            break;
        case TextEditor::SelectType::ALL:
            gtk_text_buffer_get_bounds(this->buffer.get(), &startPos, &endPos);
            break;
    }

    gtk_text_buffer_select_range(this->buffer.get(), &startPos, &endPos);
    if (this->mouseDown && ty != TextEditor::SelectType::ALL) {
        this->multiClickAnchor =
                MultiClickAnchor{ty, gtk_text_iter_get_offset(&startPos), gtk_text_iter_get_offset(&endPos)};
    }

    control->setCopyCutEnabled(gtk_text_buffer_get_has_selection(this->buffer.get()));

    // Selection highlighting is handled through Pango attributes
    this->layoutStatus = LayoutStatus::NEEDS_ATTRIBUTES_UPDATE;
    this->repaintEditor(false);
    this->updateFormattingActions();
}

void TextEditor::moveCursor(GtkMovementStep step, int count, bool extendSelection) {
    resetImContext();

    GtkTextIter insert = getIteratorAtCursor(this->buffer.get());
    GtkTextIter newplace = insert;

    bool updateVirtualCursor = true;

    switch (step) {
        case GTK_MOVEMENT_LOGICAL_POSITIONS:  // not used!?
            gtk_text_iter_forward_visible_cursor_positions(&newplace, count);
            break;
        case GTK_MOVEMENT_VISUAL_POSITIONS:
            if (count < 0) {
                gtk_text_iter_backward_cursor_position(&newplace);
            } else {
                gtk_text_iter_forward_cursor_position(&newplace);
            }
            break;

        case GTK_MOVEMENT_WORDS:
            if (count < 0) {
                gtk_text_iter_backward_visible_word_starts(&newplace, -count);
            } else if (count > 0) {
                if (!gtk_text_iter_forward_visible_word_ends(&newplace, count)) {
                    gtk_text_iter_forward_to_line_end(&newplace);
                }
            }
            break;

        case GTK_MOVEMENT_DISPLAY_LINES:
            updateVirtualCursor = false;
            jumpALine(&newplace, count);
            break;

        case GTK_MOVEMENT_PARAGRAPHS:
            if (count > 0) {
                if (!gtk_text_iter_ends_line(&newplace)) {
                    gtk_text_iter_forward_to_line_end(&newplace);
                    --count;
                }
                gtk_text_iter_forward_visible_lines(&newplace, count);
                gtk_text_iter_forward_to_line_end(&newplace);
            } else if (count < 0) {
                if (gtk_text_iter_get_line_offset(&newplace) > 0) {
                    gtk_text_iter_set_line_offset(&newplace, 0);
                }
                gtk_text_iter_forward_visible_lines(&newplace, count);
                gtk_text_iter_set_line_offset(&newplace, 0);
            }
            break;

        case GTK_MOVEMENT_DISPLAY_LINE_ENDS:
        case GTK_MOVEMENT_PARAGRAPH_ENDS:
            if (count > 0) {
                if (!gtk_text_iter_ends_line(&newplace)) {
                    gtk_text_iter_forward_to_line_end(&newplace);
                }
            } else if (count < 0) {
                gtk_text_iter_set_line_offset(&newplace, 0);
            }
            break;

        case GTK_MOVEMENT_BUFFER_ENDS:
            if (count > 0) {
                gtk_text_buffer_get_end_iter(this->buffer.get(), &newplace);
            } else if (count < 0) {
                gtk_text_buffer_get_iter_at_offset(this->buffer.get(), &newplace, 0);
            }
            break;

        default:
            break;
    }

    // call moveCursorIterator() even if the cursor hasn't moved, since it cancels the selection
    moveCursorIterator(&newplace, extendSelection);

    if (updateVirtualCursor) {
        computeVirtualCursorPosition();
    }

    if (gtk_text_iter_equal(&insert, &newplace)) {
        gtk_widget_error_bell(this->xournalWidget);
    }
}

void TextEditor::findPos(GtkTextIter* iter, double xPos, double yPos) const {
    int index = 0;
    int trailing = 0;
    PangoLayout* pl = this->getUpToDateLayout();
    // The return value only tells whether the point is on a glyph. Beside, above or below the text, index and trailing
    // are the closest position: the end of that line.
    pango_layout_xy_to_index(pl, round_cast<int>(xPos * PANGO_SCALE), round_cast<int>(yPos * PANGO_SCALE), &index,
                             &trailing);
    /*
     * trailing is non-zero iff the abscissa is past the middle of the grapheme.
     * In this case, it contains the length of the grapheme in utf8 char count.
     * This way, we put the cursor after the grapheme when clicking past the middle of the grapheme.
     */
    *iter = getIteratorAtByteOffset(this->buffer.get(), index);
    gtk_text_iter_forward_chars(iter, trailing);

    // Behind the space a line wraps at is the start of the next line: stay on the line which was clicked
    GtkTextIter before = *iter;
    if (trailing > 0 && gtk_text_iter_backward_char(&before) && g_unichar_isspace(gtk_text_iter_get_char(&before))) {
        int clickedLine = 0;
        int cursorLine = 0;
        pango_layout_index_to_line_x(pl, index, false, &clickedLine, nullptr);
        pango_layout_index_to_line_x(pl, getByteOffsetOfIterator(*iter), false, &cursorLine, nullptr);
        if (cursorLine != clickedLine) {
            *iter = before;
        }
    }
}

void TextEditor::updateTextElementContent() {
    const std::string content = cloneToStdString(this->buffer.get());
    this->textElement->setText(content);

    std::vector<Text::StyleRun> runs;
    GtkTextIter iter;
    GtkTextIter end;
    gtk_text_buffer_get_start_iter(this->buffer.get(), &iter);
    gtk_text_buffer_get_end_iter(this->buffer.get(), &end);

    size_t byteOffset = 0;
    int charOffset = 0;

    while (!gtk_text_iter_equal(&iter, &end)) {
        GtkTextIter next = iter;
        gtk_text_iter_forward_to_tag_toggle(&next, nullptr);
        if (gtk_text_iter_equal(&next, &iter)) {
            break;
        }

        size_t finishByte = 0;
        int nextCharOffset = charOffset;
        if (gtk_text_iter_is_end(&next)) {
            finishByte = content.size();
            nextCharOffset = gtk_text_iter_get_offset(&next);
        } else {
            nextCharOffset = gtk_text_iter_get_offset(&next);
            const int deltaChars = nextCharOffset - charOffset;
            size_t pos = byteOffset;
            for (int i = 0; i < deltaChars && pos < content.size(); ++i) {
                const char* nextCh = g_utf8_next_char(content.data() + pos);
                pos = static_cast<size_t>(nextCh - content.data());
            }
            finishByte = std::min(pos, content.size());
        }

        // setStyleRuns drops the runs in the base style
        Text::StyleRun run = getStyleAtIterator(iter);
        run.start = byteOffset;
        run.end = finishByte;
        if (!runs.empty() && runs.back().end == byteOffset && runs.back().sameStyle(run)) {
            runs.back().end = finishByte;
        } else {
            runs.push_back(std::move(run));
        }

        iter = next;
        byteOffset = finishByte;
        charOffset = nextCharOffset;
    }

    this->textElement->setStyleRuns(std::move(runs));
}

void TextEditor::contentsChanged(bool forceCreateUndoAction) {
    (void)forceCreateUndoAction;
    this->updateTextElementContent();
    this->updateFormattingActions();
    this->layoutStatus = LayoutStatus::NEEDS_COMPLETE_UPDATE;
    this->computeVirtualCursorPosition();
    if (this->textEditHistoryGroupDepth == 0) {
        this->recordTextEditHistory();
    }
}

void TextEditor::markPos(double x, double y, bool extendSelection) {
    GtkTextIter newplace = getIteratorAtCursor(this->buffer.get());

    findPos(&newplace, x, y);

    // call moveCursorIterator() even if the cursor hasn't moved, since it cancels the selection
    moveCursorIterator(&newplace, extendSelection);
    computeVirtualCursorPosition();
}

void TextEditor::mousePressed(double x, double y) {
    this->mouseDown = true;
    this->multiClickAnchor.reset();
    placeCursor(x, y);
}

void TextEditor::placeCursor(double x, double y) {
    this->resetImContext();
    // Todo select if SHIFT is pressed
    auto p = this->textElement->getTransformation().inverse() * xoj::util::Point<double>(x, y);
    this->markPos(p.x, p.y, false);
}

void TextEditor::mouseMoved(double x, double y) {
    if (!this->mouseDown) {
        return;
    }
    auto p = this->textElement->getTransformation().inverse() * xoj::util::Point<double>(x, y);
    if (!this->multiClickAnchor) {
        this->markPos(p.x, p.y, true);
        return;
    }
    // Dragging after a double/triple click: keep the clicked word (paragraph) selected and grow by whole words, as
    // in GTK text fields. A plain char-wise drag would cut the word at the pointer on the slightest movement.
    const auto& anchor = *this->multiClickAnchor;
    GtkTextIter pos = getIteratorAtCursor(this->buffer.get());
    findPos(&pos, p.x, p.y);
    GtkTextIter anchorStart, anchorEnd;
    gtk_text_buffer_get_iter_at_offset(this->buffer.get(), &anchorStart, anchor.start);
    gtk_text_buffer_get_iter_at_offset(this->buffer.get(), &anchorEnd, anchor.end);
    GtkTextIter from = anchorEnd;  // the fixed end
    GtkTextIter to = anchorStart;  // the end following the pointer
    const int offset = gtk_text_iter_get_offset(&pos);
    if (anchor.type == SelectType::WORD && offset < anchor.start) {
        to = pos;
        if (gtk_text_iter_inside_word(&to) && !gtk_text_iter_starts_word(&to)) {
            gtk_text_iter_backward_word_start(&to);
        }
    } else if (anchor.type == SelectType::WORD && offset > anchor.end) {
        from = anchorStart;
        to = pos;
        if (gtk_text_iter_inside_word(&to) && !gtk_text_iter_ends_word(&to)) {
            gtk_text_iter_forward_word_end(&to);
        }
    }
    gtk_text_buffer_select_range(this->buffer.get(), &to, &from);
    control->setCopyCutEnabled(gtk_text_buffer_get_has_selection(this->buffer.get()));
    this->layoutStatus = LayoutStatus::NEEDS_ATTRIBUTES_UPDATE;
    this->repaintEditor(false);
    this->updateFormattingActions();
}

void TextEditor::mouseReleased() {
    this->mouseDown = false;
    this->multiClickAnchor.reset();
}

bool TextEditor::isEventInEditor(double x, double y) const {
    const auto p = this->textElement->getTransformation().inverse() * xoj::util::Point<double>(x, y);
    if (this->labelShape) {
        // The whole wrap box of a label belongs to the editor, even where a short line leaves it empty
        const xoj::util::Rectangle<double> box{{0, 0}, this->boxes.theoreticalSize};
        if (box.contains(p)) {
            return true;
        }
    }
    return this->boxes.effectiveBounds.contains(p);
}

auto TextEditor::getLinkAt(double x, double y) const -> std::optional<xoj::interaction::FoundLink> {
    for (auto& words: xoj::view::linkedWordsOf(this->textElement->getTransformation(), this->getUpToDateLayout())) {
        if (words.contains({x, y})) {
            return xoj::interaction::FoundLink{
                    words.target, std::make_shared<xoj::view::UnderlineLook>(std::move(words.lines)), true};
        }
    }
    return std::nullopt;
}

void TextEditor::jumpALine(GtkTextIter* textIter, int count) {
    count += this->virtualCursorPosition.pangoLineNumber;
    if (count < 0) {
        return;
    }

    PangoLayoutLine* line = pango_layout_get_line_readonly(this->getUpToDateLayout(), count);
    if (line == nullptr) {
        return;
    }
    this->virtualCursorPosition.pangoLineNumber = count;

    int index = 0;
    int trailing = 0;
    pango_layout_line_x_to_index(line, this->virtualCursorPosition.abscissa, &index, &trailing);
    /*
     * trailing is non-zero iff the abscissa is past the middle of the grapheme.
     * In this case, it contains the length of the grapheme in utf8 char count.
     */
    *textIter = getIteratorAtByteOffset(this->buffer.get(), index);
    gtk_text_iter_forward_chars(textIter, trailing);
}

void TextEditor::computeVirtualCursorPosition() {
    int offset = getByteOffsetOfCursor(this->buffer.get());

    pango_layout_index_to_line_x(this->getUpToDateLayout(), offset, 0, &this->virtualCursorPosition.pangoLineNumber,
                                 &this->virtualCursorPosition.abscissa);
}

void TextEditor::moveCursorIterator(const GtkTextIter* newLocation, gboolean extendSelection) {
    bool selectionChanged = true;
    if (extendSelection) {
        if (auto oldLoc = getIteratorAtCursor(this->buffer.get()); gtk_text_iter_equal(newLocation, &oldLoc)) {
            // Nothing changed
            return;
        }
        gtk_text_buffer_move_mark_by_name(this->buffer.get(), "insert", newLocation);
        control->setCopyCutEnabled(gtk_text_buffer_get_has_selection(this->buffer.get()));
    } else {
        // if !extendSelection, we clear the selection even if the cursor does not move
        selectionChanged = gtk_text_buffer_get_has_selection(this->buffer.get());
        gtk_text_buffer_place_cursor(this->buffer.get(), newLocation);
        control->setCopyCutEnabled(false);
    }

    if (!this->bufferEmpty()) {  // An empty text has only one place: the cursor cannot leave it
        this->typing = {};
    }

    if (this->cursorBlink) {
        // Whenever the cursor moves, the blinking cycle restarts from the start (i.e. the cursor is first shown).
        this->cursorVisible = false;  // Will be toggled to true by BlinkTimer::callback before the repaint
        blinkCallback(this);
    }

    if (selectionChanged) {
        // The selection background color is set through Pango attributes
        this->layoutStatus = LayoutStatus::NEEDS_ATTRIBUTES_UPDATE;
        // Repaint the entire box. Computing the exact area that was (un)selected would be better but complicated
        this->repaintEditor(false);
    } else {
        repaintCursorAfterChange();
    }
    this->updateFormattingActions();
}

void TextEditor::updateCursorBox() {
    this->cursorBox = computeCursorBox();

    if (!viewPool->empty()) {
        // Inform the IM of the cursor location (for word selection popup's location)
        // We use the first view as the main view, as far as the IM is concerned
        auto box = viewPool->front().toWidgetCoordinates(textElement->getTransformation() *
                                                         xoj::util::Rectangle<double>(this->cursorBox));

        GdkRectangle cursorRect;  // cursor position in window coordinates
        cursorRect.x = static_cast<int>(box.x);
        cursorRect.y = static_cast<int>(box.y);
        cursorRect.height = static_cast<int>(box.height);
        cursorRect.width = static_cast<int>(box.width);
        gtk_im_context_set_cursor_location(this->imContext.get(), &cursorRect);
    }
}

void TextEditor::updateDraggableIcons() const {
    if (moveIcon && extendIcon && !viewPool->empty()) {
        // We use the first view as the main view
        auto moveIconPos = viewPool->front().toWidgetCoordinates(textElement->getTransformation().shift);
        auto extendIconPos = viewPool->front().toWidgetCoordinates(
                textElement->getTransformation() * xoj::util::Point<double>(boxes.theoreticalSize.width, 0));

        moveIcon->setPosition({round_cast<int>(moveIconPos.x), round_cast<int>(moveIconPos.y)});
        extendIcon->setPosition({round_cast<int>(extendIconPos.x), round_cast<int>(extendIconPos.y)});
    }
}

static auto whitespace(gunichar ch, gpointer user_data) -> gboolean { return (ch == ' ' || ch == '\t'); }

static auto not_whitespace(gunichar ch, gpointer user_data) -> gboolean { return !whitespace(ch, user_data); }

static auto find_whitepace_region(const GtkTextIter* center, GtkTextIter* start, GtkTextIter* end) -> gboolean {
    *start = *center;
    *end = *center;

    if (gtk_text_iter_backward_find_char(start, not_whitespace, nullptr, nullptr)) {
        gtk_text_iter_forward_char(start); /* we want the first whitespace... */
    }
    if (whitespace(gtk_text_iter_get_char(end), nullptr)) {
        gtk_text_iter_forward_find_char(end, not_whitespace, nullptr, nullptr);
    }

    return !gtk_text_iter_equal(start, end);
}

void TextEditor::deleteFromCursor(GtkDeleteType type, int count) {

    this->prepareTextEditHistory();
    this->resetImContext();

    if (type == GTK_DELETE_CHARS) {
        // Char delete deletes the selection, if one exists
        if (gtk_text_buffer_delete_selection(this->buffer.get(), true, true)) {
            control->setCopyCutEnabled(false);
            this->contentsChanged(true);
            this->repaintEditor();
            return;
        }
    }

    GtkTextIter insert = getIteratorAtCursor(this->buffer.get());

    GtkTextIter start = insert;
    GtkTextIter end = insert;

    switch (type) {
        case GTK_DELETE_CHARS:
            gtk_text_iter_forward_cursor_positions(&end, count);
            break;

        case GTK_DELETE_WORD_ENDS:
            if (count > 0) {
                gtk_text_iter_forward_word_ends(&end, count);
            } else if (count < 0) {
                gtk_text_iter_backward_word_starts(&start, 0 - count);
            }
            break;

        case GTK_DELETE_WORDS:
            break;

        case GTK_DELETE_DISPLAY_LINE_ENDS:
            break;

        case GTK_DELETE_DISPLAY_LINES:
            break;

        case GTK_DELETE_PARAGRAPH_ENDS:
            if (count > 0) {
                /* If we're already at a newline, we need to
                 * simply delete that newline, instead of
                 * moving to the next one.
                 */
                if (gtk_text_iter_ends_line(&end)) {
                    gtk_text_iter_forward_line(&end);
                    --count;
                }

                while (count > 0) {
                    if (!gtk_text_iter_forward_to_line_end(&end)) {
                        break;
                    }

                    --count;
                }
            } else if (count < 0) {
                if (gtk_text_iter_starts_line(&start)) {
                    gtk_text_iter_backward_line(&start);
                    if (!gtk_text_iter_ends_line(&end)) {
                        gtk_text_iter_forward_to_line_end(&start);
                    }
                } else {
                    gtk_text_iter_set_line_offset(&start, 0);
                }
                ++count;

                gtk_text_iter_backward_lines(&start, -count);
            }
            break;

        case GTK_DELETE_PARAGRAPHS:
            if (count > 0) {
                gtk_text_iter_set_line_offset(&start, 0);
                gtk_text_iter_forward_to_line_end(&end);

                /* Do the lines beyond the first. */
                while (count > 1) {
                    gtk_text_iter_forward_to_line_end(&end);
                    --count;
                }
            }

            break;

        case GTK_DELETE_WHITESPACE: {
            find_whitepace_region(&insert, &start, &end);
        } break;

        default:
            break;
    }

    if (!gtk_text_iter_equal(&start, &end)) {
        gtk_text_buffer_begin_user_action(this->buffer.get());

        if (!gtk_text_buffer_delete_interactive(this->buffer.get(), &start, &end, true)) {
            gtk_widget_error_bell(this->xournalWidget);
        }

        gtk_text_buffer_end_user_action(this->buffer.get());
    } else {
        gtk_widget_error_bell(this->xournalWidget);
    }

    this->contentsChanged();
    this->repaintEditor();
}

void TextEditor::backspace() {

    this->prepareTextEditHistory();
    resetImContext();

    // Backspace deletes the selection, if one exists
    if (gtk_text_buffer_delete_selection(this->buffer.get(), true, true)) {
        control->setCopyCutEnabled(false);
        this->contentsChanged();
        this->repaintEditor();
        return;
    }

    GtkTextIter insert = getIteratorAtCursor(this->buffer.get());

    if (gtk_text_buffer_backspace(this->buffer.get(), &insert, true, true)) {
        this->contentsChanged();
        this->repaintEditor();
    } else {
        gtk_widget_error_bell(this->xournalWidget);
    }
}

void TextEditor::linebreak() {
    this->resetImContext();
    iMCommitCallback(nullptr, "\n", this);

    control->getCursor()->setInvisible(true);
}

void TextEditor::tabulation() {
    resetImContext();
    Settings* settings = control->getSettings();
    if (!settings->getUseSpacesAsTab()) {
        iMCommitCallback(nullptr, "\t", this);
    } else {
        std::string indent(static_cast<size_t>(settings->getNumberOfSpacesForTab()), ' ');
        iMCommitCallback(nullptr, indent.c_str(), this);
    }

    control->getCursor()->setInvisible(true);
}


void TextEditor::copyToClipboard() const {
    auto* clipboard = gtk_widget_get_clipboard(this->xournalWidget);
    gtk_text_buffer_copy_clipboard(this->buffer.get(), clipboard);
}

void TextEditor::cutToClipboard() {
    this->prepareTextEditHistory();
    auto* clipboard = gtk_widget_get_clipboard(this->xournalWidget);
    gtk_text_buffer_cut_clipboard(this->buffer.get(), clipboard, true);

    this->contentsChanged(true);
    this->repaintEditor();
}

namespace {
struct PasteRequest {
    TextEditor* editor;
    xoj::util::GObjectSPtr<GCancellable> cancellable;
};
}  // namespace

void TextEditor::pasteFromClipboard() {
    auto* clipboard = gtk_widget_get_clipboard(this->xournalWidget);
    // The clipboard is read asynchronously. The request owns a reference on the cancellable, which is cancelled by the
    // destructor: the editor must not be accessed once the cancellable is cancelled.
    auto* req = new PasteRequest{this, this->pasteCancellable};
    gdk_clipboard_read_text_async(
            clipboard, this->pasteCancellable.get(),
            +[](GObject* source, GAsyncResult* result, gpointer userData) {
                std::unique_ptr<PasteRequest> req(static_cast<PasteRequest*>(userData));
                xoj::util::GErrorGuard err{};
                auto text = xoj::util::OwnedCString::assumeOwnership(
                        gdk_clipboard_read_text_finish(GDK_CLIPBOARD(source), result, xoj::util::out_ptr(err)));
                if (g_cancellable_is_cancelled(req->cancellable.get())) {
                    return;  // The editor is gone
                }
                if (text) {
                    req->editor->insertPastedText(text.get());
                }
            },
            req);
}

void TextEditor::insertPastedText(const char* text) {
    if (size_t start = 0, end = 0; getSelectionByteRange(start, end)) {
        const auto link = linkFromWebAddress(text);
        const auto selected = this->textElement->getText().substr(start, end - start);
        if (link && !linkFromWebAddress(selected)) {
            this->setLink(start, end, link);
            return;
        }
    }

    // The history group is opened and closed within this call: it can never be left open by a failed or empty paste
    this->beginTextEditHistoryGroup();
    gtk_text_buffer_begin_user_action(this->buffer.get());
    if (gtk_text_buffer_get_has_selection(this->buffer.get())) {
        gtk_text_buffer_delete_selection(this->buffer.get(), true, true);
        this->control->setCopyCutEnabled(false);
    }
    const size_t insertionStart = static_cast<size_t>(getByteOffsetOfCursor(this->buffer.get()));
    if (!gtk_text_buffer_insert_interactive_at_cursor(this->buffer.get(), text, -1, true)) {
        gtk_widget_error_bell(this->xournalWidget);
    } else {
        const size_t insertionEnd = static_cast<size_t>(getByteOffsetOfCursor(this->buffer.get()));
        this->applyTypingStyle(insertionStart, insertionEnd);
    }
    gtk_text_buffer_end_user_action(this->buffer.get());

    this->contentsChanged(true);
    this->repaintEditor();

    // Wrap a line which now reaches over the right edge of the page. The wrap width is in the text's own units: divide
    // the distance on the page by how far one unit of a line reaches to the right.
    const double overflow = this->previousBoundingBox.maxX - this->page->getWidth();
    const double reach = this->textElement->getTransformation().applyToVector({1, 0}).x;
    if (this->textElement->getWrap() == Text::NO_WRAP && overflow > 0 && reach > 0) {
        const double wrap = this->boxes.theoreticalSize.width - overflow / reach;
        if (wrap > 0) {
            this->textElement->setWrap(wrap);
            this->currentWrapWidth = wrap;
            this->layoutStatus = LayoutStatus::NEEDS_PARAMETERS_UPDATE;
            this->repaintEditor(true);
        }
    }

    this->endTextEditHistoryGroup();
}

void TextEditor::commitImContext() {
    if (!this->needImReset) {
        return;
    }
    // Ask the IM to commit any open preedit before resetting. GTK's built-in GtkIMContextSimple discards
    // an open Ctrl+Shift+U sequence on gtk_im_context_reset(), whereas feeding Return commits a valid
    // composed character and leaves incomplete ones uncommitted without inserting a newline.
    if (this->preeditString && this->preeditString[0] != '\0' && this->xournalWidget) {
        GdkDisplay* display = gtk_widget_get_display(this->xournalWidget);
        GtkRoot* root = gtk_widget_get_root(this->xournalWidget);
        GdkSurface* surface = root ? gtk_native_get_surface(GTK_NATIVE(root)) : nullptr;
        GdkSeat* seat = display ? gdk_display_get_default_seat(display) : nullptr;
        GdkDevice* keyboard = seat ? gdk_seat_get_keyboard(seat) : nullptr;
        GdkKeymapKey* keys = nullptr;
        int nKeys = 0;
        if (display && surface && gdk_display_map_keyval(display, GDK_KEY_Return, &keys, &nKeys) && nKeys > 0) {
            const guint keycode = keys[0].keycode;
            const int group = keys[0].group;
            g_free(keys);
            gtk_im_context_filter_key(this->imContext.get(), TRUE, surface, keyboard, GDK_CURRENT_TIME, keycode,
                                      static_cast<GdkModifierType>(0), group);
        } else {
            g_free(keys);
        }
    }
    this->resetImContext();
}

void TextEditor::resetImContext() {
    if (this->needImReset) {
        this->needImReset = false;
        gtk_im_context_reset(this->imContext.get());
    }
}

/*
 * Blink!
 */
void TextEditor::blinkCallback(TextEditor* te) {
    te->cursorVisible = !te->cursorVisible;
    auto time = te->cursorVisible ? te->cursorBlinkingTimeOn : te->cursorBlinkingTimeOff;
    te->blinkTimer = g_timeout_add(time, xoj::util::wrap_for_once_v<blinkCallback>, te);

    auto dirtyRange = Range(te->textElement->getTransformation() * xoj::util::Rectangle<double>(te->cursorBox));
    te->viewPool->dispatch(xoj::view::TextEditionView::FLAG_DIRTY_REGION, dirtyRange);
}

void TextEditor::setTextToPangoLayout(PangoLayout* pl) const {
    std::string_view preed(preeditString);

    if (!preed.empty()) {
        // When using an Input Method, we need to insert the preeditString into the text at the cursor location
        std::string txt = cloneWithInsertToStdString(this->buffer.get(), preed);

        int pos = getByteOffsetOfCursor(this->buffer.get());
        auto attrlist = this->textElement->createPangoAttrList();
        pango_attr_list_splice(attrlist.get(), this->preeditAttrList.get(), pos, static_cast<int>(preed.length()));

        pango_layout_set_text(pl, txt.c_str(), static_cast<int>(txt.length()));
        pango_layout_set_attributes(pl, attrlist.get());
    } else {
        setSelectionAttributesToPangoLayout(pl);
        pango_layout_set_text(pl, cloneToCString(this->buffer.get()).get(), -1);
    }
}

Color TextEditor::getSelectionColor() const {
    return this->control->getSettings()->getCanvasColor(CanvasRole::TextSelection);
}

Color TextEditor::getLinkColor() const {
    return this->control->getSettings()->getCanvasColor(CanvasRole::LinkHighlight);
}

void TextEditor::setSelectionAttributesToPangoLayout(PangoLayout* pl) const {
    auto attrlist = this->textElement->createPangoAttrList();

    GtkTextIter start;
    GtkTextIter end;
    bool hasSelection = gtk_text_buffer_get_selection_bounds(this->buffer.get(), &start, &end);

    if (hasSelection) {
        const auto selectionColorU16 = Util::argb_to_ColorU16(this->getSelectionColor());
        const auto selectionStart = static_cast<size_t>(getByteOffsetOfIterator(start));
        const auto selectionEnd = static_cast<size_t>(getByteOffsetOfIterator(end));
        const auto insert = [&](PangoAttribute* attrib, size_t from, size_t to) {
            attrib->start_index = static_cast<unsigned int>(from);
            attrib->end_index = static_cast<unsigned int>(to);
            pango_attr_list_change(attrlist.get(), attrib);  // attrlist takes ownership of attrib
        };
        insert(pango_attr_background_new(selectionColorU16.red, selectionColorU16.green, selectionColorU16.blue),
               selectionStart, selectionEnd);
        // The highlight lies below the selection: let it show through, or highlighting a selection would show nothing
        for (const auto& run: this->textElement->getStyleRuns()) {
            const size_t from = std::max(run.start, selectionStart);
            const size_t to = std::min(run.end, selectionEnd);
            if (run.highlight && from < to) {
                insert(pango_attr_background_alpha_new(SELECTION_ALPHA_ON_HIGHLIGHT), from, to);
            }
        }
    }

    pango_layout_set_attributes(pl, attrlist.get());
}

void TextEditor::updateBoxes() {
    /*
     * NB: we cannot rely on Text::calcSize directly, since it would not take the size changes due to the IM
     * preeditString into account.
     */
    this->boxes = Text::computeBoxesForLayout(getUpToDateLayout(), this->currentWrapWidth);
    if (this->labelShape) {
        // Keep the text centred on the label box while it grows or shrinks (the shape grows on commit)
        this->placeLabelText();
    }
    /*
     * The view draws its frame around the theoretical box, which starts at the text origin, while the ink may start
     * further in (centred or right-aligned text). Cover both, or the part of the frame left of the ink is never
     * invalidated and leaves stale edges behind when the box grows. The frame's padding and border are added by
     * TextEditionView (repaintMargin).
     */
    const auto& m = this->textElement->getTransformation();
    const xoj::util::Rectangle<double> frameBox{{0, 0}, boxes.theoreticalSize};
    this->previousBoundingBox = Range(m * boxes.effectiveBounds).unite(Range(m * frameBox));
}

auto TextEditor::getUpToDateLayout() const -> PangoLayout* {
    switch (layoutStatus) {
        case LayoutStatus::NEEDS_COMPLETE_UPDATE:
            setTextToPangoLayout(this->layout.get());
            break;
        case LayoutStatus::NEEDS_ATTRIBUTES_UPDATE:
            setSelectionAttributesToPangoLayout(this->layout.get());
            break;
        case LayoutStatus::NEEDS_PARAMETERS_UPDATE:
            pango_layout_set_width(this->layout.get(), round_cast<int>(this->currentWrapWidth * PANGO_SCALE));
            pango_layout_set_justify(layout.get(), this->textElement->getJustify());
            pango_layout_set_alignment(layout.get(), this->textElement->getAlign().toPango());
            break;
        case LayoutStatus::UP_TO_DATE:
            break;
    }
    layoutStatus = LayoutStatus::UP_TO_DATE;
    return this->layout.get();
}

auto TextEditor::getCursorBox() const -> const Range& { return this->cursorBox; }

bool TextEditor::isCursorVisible() const { return cursorVisible; }

auto TextEditor::computeCursorBox() const -> Range {
    // Compute the bounding box of the active grapheme (i.e. the one just after the cursor)
    int offset = getByteOffsetOfCursor(this->buffer.get());
    if (this->preeditString && this->preeditCursor != 0) {
        const gchar* preeditText = this->preeditString.get();
        offset += static_cast<int>(g_utf8_offset_to_pointer(preeditText, preeditCursor) - preeditText);
    }
    PangoRectangle rect = {0};
    pango_layout_index_to_pos(getUpToDateLayout(), offset, &rect);
    const double ratio = 1.0 / PANGO_SCALE;

    // Warning: rect.width could be negative (e.g. for languages written from right to left).
    Range res(rect.x * ratio, rect.y * ratio);
    res.addPoint((rect.x + (cursorOverwrite ? rect.width : 0.0)) * ratio, (rect.y + rect.height) * ratio);
    return res;
}

void TextEditor::repaintEditor(bool sizeChanged) {
    Range dirtyRange(this->previousBoundingBox);
    if (sizeChanged) {
        this->updateBoxes();
        dirtyRange = dirtyRange.unite(this->previousBoundingBox);
    }
    this->updateCursorBox();
    this->updateDraggableIcons();
    this->viewPool->dispatch(xoj::view::TextEditionView::FLAG_DIRTY_REGION, dirtyRange);
}

void TextEditor::repaintCursorAfterChange() {
    const auto& m = this->textElement->getTransformation();
    auto dirtyRange = Range(m * xoj::util::Rectangle<double>(this->cursorBox));
    this->updateCursorBox();
    dirtyRange = dirtyRange.unite(Range(m * xoj::util::Rectangle<double>(this->cursorBox)));
    this->viewPool->dispatch(xoj::view::TextEditionView::FLAG_DIRTY_REGION, dirtyRange);
}

void TextEditor::finalizeEdition() {

    auto* db = this->control->getActionDatabase();
    auto* th = this->control->getToolHandler();
    db->setActionState(Action::FONT, this->control->getSettings()->getFont().asString().c_str());
    db->setActionState(Action::TEXT_ALIGNMENT, th->getTextAlignment());
    db->setActionState(Action::TEXT_JUSTIFY, th->getTextJustify());
    db->setActionState(Action::TOOL_COLOR, th->getColorMaskAlpha());
    for (auto action: {Action::TEXT_BOLD, Action::TEXT_ITALIC, Action::TEXT_UNDERLINE, Action::TEXT_STRIKETHROUGH,
                       Action::TEXT_SUPERSCRIPT, Action::TEXT_SUBSCRIPT}) {
        db->setActionState(action, false);
        db->enableAction(action, th->activeCanvasTool().formatsNewText());
    }
    // Unlike the others no formatting a new text box can start with
    db->setActionState(Action::TEXT_HIGHLIGHT, false);
    db->enableAction(Action::TEXT_HIGHLIGHT, false);
    // As Control::setClipboardHandlerSelection() does
    auto* window = this->control->getWindow();
    db->enableAction(Action::EDIT_LINK, window && window->getXournal()->getSelection());
    if (th->activeCanvasTool().formatsNewText()) {
        // Back to the formatting the next new text box starts with
        this->control->getStyleController().syncTextDefaultActions();
    }
    this->notifyStyleBar();

    this->viewPool->dispatchAndClear(xoj::view::TextEditionView::FINALIZATION_REQUEST, this->previousBoundingBox);
    this->updateTextElementContent();
    this->noteUncommittedWork();
    if (this->getUncommittedWork()) {
        this->writeBack(false);
    }

    // What was opened, or written back before, and has not changed since: no undo step, and what can be redone stays
    if (Element* unchanged = this->labelShape ? static_cast<Element*>(this->labelShape) : this->originalTextElement) {
        if (this->labelShape) {
            std::shared_lock lock(*this->control->getDocument());
            if (!this->findLayerOfLabelShape()) {
                return;  // The shape left the page while its label was edited
            }
        }
        this->page->fireElementChanged(unchanged);
    }
}

void TextEditor::commit() {
    this->commitImContext();
    this->updateTextElementContent();
    this->noteUncommittedWork();
    if (this->getUncommittedWork()) {
        this->writeBack(true);
        this->initializeTextEditHistory();
    }
}

void TextEditor::noteUncommittedWork() {
    const bool empty = this->bufferEmpty();
    UncommittedWork work{nullptr, nullptr, nullptr, empty ? std::string() : serialized(*this->textElement)};
    const auto last = this->getUncommittedWork();
    if (last && last->content == work.content) {
        return;  // Only the cursor moved, or the style of what is typed next changed
    }

    bool changed = false;
    if (this->labelShape) {
        // No layer: the shape left the page, there is nothing to write the label to
        work.layer = this->findLayerOfLabelShape();
        work.instead = this->labelShape;
        changed = work.layer &&
                  !xoj::shape::sameLabel(this->labelBefore.get(), empty ? nullptr : this->textElement.get());
        if (changed) {
            auto shape = std::make_unique<Shape>(*this->labelShape);
            shape->setLabel(empty ? nullptr : this->textElement->cloneText());
            work.copy = std::move(shape);
        }
    } else {
        const Layer* target = this->resolveOriginatingLayer();
        work.layer = target;
        work.instead = this->originalTextElement;
        changed = empty ? this->originalTextElement != nullptr : !keepsOriginal(*target);
        if (changed && !empty) {
            work.copy = this->textElement->cloneText();
        }
    }
    if (work.copy) {
        work.copy->getBoundingBox();  // Calculated here once and for all, see UncommittedWork
    }

    if (changed || last) {
        this->setUncommittedWork(changed ? std::make_shared<const UncommittedWork>(std::move(work)) : nullptr);
        this->control->setUncommittedChange(changed);
    }
}

void TextEditor::setUncommittedWork(std::shared_ptr<const UncommittedWork> work) {
    std::lock_guard lock(this->uncommittedMutex);
    this->uncommitted.swap(work);
}

auto TextEditor::getUncommittedWork() const -> std::shared_ptr<const UncommittedWork> {
    // Held by others for no longer than it takes to copy a pointer, unless the program crashed right there
    std::unique_lock lock(this->uncommittedMutex, std::chrono::seconds(1));
    return lock.owns_lock() ? this->uncommitted : nullptr;
}

auto TextEditor::copyHeldElements(const Layer* layer) const -> InsertionOrder {
    InsertionOrder elements;
    if (const auto work = this->getUncommittedWork(); work && work->layer == layer && !work->instead) {
        elements.emplace_back(work->copy->clone(), Element::InvalidIndex);
    }
    return elements;
}

auto TextEditor::copyReplacements(const Layer* layer) const -> std::vector<Replacement> {
    std::vector<Replacement> replacements;
    if (const auto work = this->getUncommittedWork(); work && work->layer == layer && work->instead) {
        replacements.push_back({work->instead, work->copy ? work->copy->clone() : nullptr});
    }
    return replacements;
}

void TextEditor::writeBack(bool keepOpen) {
    if (this->labelShape) {
        this->writeBackLabel(keepOpen);
    } else {
        this->writeBackText(keepOpen);
    }
    // After the undo action was added: in between, the document does not look unchanged
    this->control->setUncommittedChange(false);
}

void TextEditor::writeBackText(bool keepOpen) {
    EditRecorder edit(*this->control->getDocument());
    std::string stepText;
    const Text* written = nullptr;
    {
        EditRecorder::Together together(edit);
        Layer& target = *resolveOriginatingLayer();
        Text* before = std::exchange(this->originalTextElement, nullptr);
        if (before && target.indexOf(before) == Element::InvalidIndex) [[unlikely]] {
            g_warning("The text which was edited is not on its layer any more");
            before = nullptr;
        }
        if (this->bufferEmpty()) {
            if (before) {
                const Element* emptied = before;
                edit.remove(this->page, target, {&emptied, 1});
                stepText = _("Erase stroke");
            }
        } else {
            std::unique_ptr<Text> after = keepOpen ? this->textElement->cloneText() : std::move(this->textElement);
            if (keepOpen) {
                this->originalTextElement = after.get();
                this->openedAs = serialized(*this->textElement);
            }
            written = after.get();
            if (before) {
                edit.replace(this->page, target, before, std::move(after), EditRecorder::Identity::SAME);
                stepText = _("Edit text");
            } else {
                stepText = xoj::undo::insertText(*written);
                edit.insert(this->page, target, std::move(after));
            }
        }
        // With the document still locked, or a save in between would write the text twice
        this->setUncommittedWork(nullptr);
    }

    if (written) {
        this->page->fireElementChanged(written);
    }
    this->control->getUndoRedoHandler()->addUndoAction(edit.finish(std::move(stepText)));
}

void TextEditor::initializeEditionAt(double x, double y) {
    // Is there already a textfield?
    Text* text = nullptr;
    std::shared_lock lock(*this->control->getDocument());

    this->layer = this->page->getSelectedLayer();

    // Should we reverse this loop to select the most recent text rather than the oldest?
    for (auto&& e: this->layer->getElements()) {
        if (e->getType() == ELEMENT_TEXT && e->hasBoundingBoxContaining(x, y)) {
            text = dynamic_cast<Text*>(e.get());
            break;
        }
    }

    if (text == nullptr) {
        lock.unlock();
        ToolHandler* h = this->control->getToolHandler();
        this->textElement = std::make_unique<Text>();
        this->textElement->setColor(h->getColor());
        this->textElement->setFont(control->getSettings()->getFont());
        this->textElement->setTransformation(
                xoj::util::Matrix::TRANSLATION(x, y - this->textElement->getBoundingBox().height / 2));
        this->textElement->setAlignment(h->getTextAlignment());
        this->textElement->setJustify(h->getTextJustify());

#ifdef ENABLE_AUDIO
        if (auto audioController = control->getAudioController(); audioController && audioController->isRecording()) {
            fs::path audioFilename = audioController->getAudioFilename();
            size_t sttime = audioController->getStartTime();
            size_t milliseconds = (as_unsigned(g_get_monotonic_time() / 1000) - sttime);
            this->textElement->setTimestamp(milliseconds);
            this->textElement->setAudioFilename(audioFilename);
        }
#endif
        this->originalTextElement = nullptr;
    } else {
        this->originalTextElement = text;
        this->textElement = text->cloneText();
        lock.unlock();

        auto* db = this->control->getActionDatabase();
        db->setActionState(Action::FONT, this->textElement->getFont().asString().c_str());
        db->setActionState(Action::TEXT_ALIGNMENT, this->textElement->getAlign());
        db->setActionState(Action::TEXT_JUSTIFY, this->textElement->getJustify());
        Color c = this->textElement->getColor();
        c.alpha = 0xff;
        db->setActionState(Action::TOOL_COLOR, c);
    }
    this->currentWrapWidth = this->textElement->getWrap();
    this->layout = this->textElement->createPangoLayout();
    this->replaceBufferContent(this->textElement->getText());
    if (this->originalTextElement) {
        this->updateTextElementContent();  // as finalizeEdition() does before it compares
        this->openedAs = serialized(*this->textElement);
    }
    this->updateBoxes();

    if (!this->originalTextElement) {
        // A new, empty text box starts with the formatting chosen on the idle Text tool
        // (after replaceBufferContent: it resets the typing style)
        const ToolHandler* h = this->control->getToolHandler();
        const XojFont& font = this->textElement->getFont();
        if (h->getTextDefaultBold() != Text::isBold(font) || h->getTextDefaultItalic() != Text::isItalic(font)) {
            this->typing.font =
                    Text::withItalic(Text::withBold(font, h->getTextDefaultBold()), h->getTextDefaultItalic());
        }
        if (h->getTextDefaultAttributes() != 0) {
            this->typing.attributes = h->getTextDefaultAttributes();
        }
        this->updateFormattingActions();
    }
    this->notifyStyleBar();
}

auto TextEditor::findLayerOfLabelShape() const -> Layer* {
    const auto found = this->page->findElement(this->labelShapeId);
    return found.element == this->labelShape ? found.layer : nullptr;
}

void TextEditor::initializeLabelEdition() {
    xoj_assert(this->labelShape);
    {
        const DocumentWrite write(*this->control->getDocument());
        this->labelShapeId = this->labelShape->getElementId();
        this->layer = this->findLayerOfLabelShape();
        if (!this->layer) {
            this->layer = this->page->getSelectedLayer();
        }

        if (const Text* old = this->labelShape->getLabel()) {
            this->labelBefore = old->cloneText();
            this->textElement = old->cloneText();
        } else {
            this->textElement = std::make_unique<Text>();
            this->textElement->setFont(this->control->getSettings()->getFont());
            Color c = this->labelShape->getColor();
            c.alpha = 0xff;
            this->textElement->setColor(c);
            this->textElement->setAlignment(TextAlignment::CENTER);
        }
        if (this->labelShape->isClosed()) {
            this->labelGeometryBefore = this->labelShape->getGeometry();
        }
        this->currentWrapWidth = this->labelShape->getLabelBox().wrapWidth;
        this->textElement->setWrap(this->currentWrapWidth);
    }

    auto* db = this->control->getActionDatabase();
    db->setActionState(Action::FONT, this->textElement->getFont().asString().c_str());
    db->setActionState(Action::TEXT_ALIGNMENT, this->textElement->getAlign());
    db->setActionState(Action::TEXT_JUSTIFY, this->textElement->getJustify());
    Color c = this->textElement->getColor();
    c.alpha = 0xff;
    db->setActionState(Action::TOOL_COLOR, c);

    this->layout = this->textElement->createPangoLayout();
    this->replaceBufferContent(this->textElement->getText());
    this->updateBoxes();
    this->notifyStyleBar();
}

void TextEditor::placeLabelText() {
    const auto box = this->labelShape->getLabelBox();
    const double height = this->boxes.theoreticalSize.height;
    this->textElement->setTransformation(xoj::util::Matrix::TRANSLATION(box.centre.x, box.centre.y)
                                                 .rotate(box.angle)
                                                 .translate(-this->currentWrapWidth / 2.0, -height / 2.0));
}

void TextEditor::writeBackLabel(bool keepOpen) {
    Shape* shape = this->labelShape;
    std::unique_ptr<Text> before;
    const ShapeGeometry geometryBefore = this->labelGeometryBefore;
    Range range;
    {
        const xoj::undo::ChangeInPlace change(*this->control->getDocument(), this->page);  // The shape may grow
        this->setUncommittedWork(nullptr);
        Layer* target = this->findLayerOfLabelShape();
        if (!target) {
            return;  // The shape left the page while its label was edited: nothing to write back to
        }
        this->layer = target;
        range = Range(shape->getBoundingBox());
        shape->setLabel(this->bufferEmpty() ? nullptr : this->textElement->cloneText());
        range = range.unite(Range(shape->getBoundingBox()));
        const Text* label = shape->getLabel();
        before = std::exchange(this->labelBefore, label ? label->cloneText() : nullptr);
        this->labelGeometryBefore = shape->getGeometry();
    }
    this->page->fireRangeChanged(range);
    this->control->getUndoRedoHandler()->addUndoAction(std::make_unique<ShapeLabelUndoAction>(
            this->page, shape, std::move(before), geometryBefore,
            this->labelBefore ? this->labelBefore->cloneText() : nullptr, this->labelGeometryBefore));

    if (keepOpen) {
        // The shape may have grown: the text goes on where the shape has it now
        this->currentWrapWidth = shape->getLabelBox().wrapWidth;
        this->textElement->setWrap(this->currentWrapWidth);
        this->layoutStatus = LayoutStatus::NEEDS_PARAMETERS_UPDATE;
        this->repaintEditor(true);
    }
}
