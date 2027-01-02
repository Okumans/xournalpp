#include "XournalView.h"

#include <algorithm>  // for max, min
#include <cstdlib>    // for abs
#include <iterator>   // for begin
#include <memory>     // for shared_ptr, make_shared, unique_ptr
#include <mutex>      // for lock_guard
#include <optional>   // for optional
#include <shared_mutex>
#include <unordered_set>
#include <utility>  // for exchange

#include <gdk/gdk.h>         // for GdkEventKey, GDK_SHIF...
#include <gdk/gdkkeysyms.h>  // for GDK_KEY_Page_Down
#include <glib-object.h>     // for g_object_ref_sink
#include <gtk/gtk.h>

#include "control/Control.h"         // for Control
#include "control/LinkFollower.h"    // for LinkFollower
#include "control/PdfCache.h"        // for PdfCache
#include "control/PdfPageDrawing.h"  // for drawWithPdf
#include "control/ScrollHandler.h"
#include "control/ToolHandler.h"             // for ToolHandler
#include "control/actions/ActionDatabase.h"  // for ScrollHandler
#include "control/canvastool/CanvasTool.h"
#include "control/commands/CommandRegistry.h"  // for CommandRegistry
#include "control/events/AppEvents.h"          // for AppEvents
#include "control/jobs/XournalScheduler.h"     // for XournalScheduler
#include "control/pages/PageController.h"
#include "control/settings/MetadataManager.h"           // for MetadataManager
#include "control/settings/Settings.h"                  // for Settings
#include "control/stylebar/StyleBarController.h"        // for StyleBarController
#include "control/tools/CursorSelectionType.h"          // for CURSOR_SELECTION_NONE
#include "control/tools/EditSelection.h"                // for EditSelection
#include "control/toolstyle/ToolController.h"           // for ToolController
#include "control/zoom/ZoomControl.h"                   // for ZoomControl
#include "gui/MainWindow.h"                             // for MainWindow
#include "gui/MediaAnimationController.h"               // for MediaAnimationController
#include "gui/PdfFloatingToolbox.h"                     // for PdfFloatingToolbox
#include "gui/Toast.h"                                  // for showToast
#include "gui/inputdevices/BareKeyShortcuts.h"          // for handleBareKey
#include "gui/inputdevices/GeometryToolInputHandler.h"  // for GeometryToolInputHandler
#include "gui/inputdevices/HandRecognition.h"           // for HandRecognition
#include "gui/inputdevices/InputContext.h"              // for InputContext
#include "gui/scroll/ScrollHandling.h"                  // for ScrollHandling
#include "gui/widgets/XournalWidget.h"                  // for gtk_xournal_get_layout
#include "model/Document.h"                             // for Document
#include "model/Element.h"                              // for Element
#include "model/Image.h"                                // for Image
#include "model/Layer.h"                                // for Layer
#include "model/PageRef.h"                              // for PageRef
#include "model/XojPage.h"                              // for XojPage
#include "model/kinds/ElementKind.h"                    // for PropertyLookup, offerOf
#include "undo/EditRecorder.h"                          // for EditRecorder
#include "undo/ElementSteps.h"                          // for deleteText
#include "undo/UndoRedoHandler.h"                       // for UndoRedoHandler
#include "util/Assert.h"                                // for xoj_assert
#include "util/Point.h"                                 // for Point
#include "util/Rectangle.h"                             // for Rectangle
#include "util/Util.h"                                  // for npos
#include "util/glib_casts.h"                            // for wrap_v
#include "util/i18n.h"
#include "util/raii/CairoWrappers.h"  // for CairoSurfaceSPtr, CairoSPtr
#include "util/safe_casts.h"          // for round_cast
#include "view/DocumentView.h"        // for DocumentView

#include "Layout.h"           // for Layout
#include "PageView.h"         // for XojPageView
#include "RepaintHandler.h"   // for RepaintHandler
#include "XournalppCursor.h"  // for XournalppCursor

using xoj::util::Rectangle;

constexpr int REGULAR_MOVE_AMOUNT = 3;
constexpr int SMALL_MOVE_AMOUNT = 1;
constexpr int LARGE_MOVE_AMOUNT = 10;
constexpr double KEYBOARD_SCALE_STEP = 1.1;
constexpr guint PRELOAD_DEBOUNCE_MILLISECONDS = 150;

std::pair<size_t, size_t> XournalView::preloadPageBounds(size_t page, size_t maxPage) {
    const size_t preloadBefore = this->control->getSettings()->getPreloadPagesBefore();
    const size_t preloadAfter = this->control->getSettings()->getPreloadPagesAfter();
    const size_t lower = page > preloadBefore ? page - preloadBefore : 0;
    const size_t upper = std::min(maxPage, page + preloadAfter + 1);
    return {lower, upper};
}

XournalView::XournalView(GtkScrolledWindow* parent, Control* control, ScrollHandling* scrollHandling):
        scrollHandling(scrollHandling), control(control) {
    Document* doc = control->getDocument();
    doc->lock_shared();
    if (doc->getPdfPageCount() != 0) {
        this->cache = std::make_shared<PdfCache>(doc->getPdfDocument(), control->getSettings());
    }
    doc->unlock_shared();

    registerListener(control);

    InputContext* inputContext = new InputContext(this, scrollHandling);
    this->widget.reset(
            gtk_xournal_new(this, inputContext, scrollHandling->getVertical(), scrollHandling->getHorizontal()),
            xoj::util::adopt);

    this->mediaAnimationController = std::make_unique<xoj::gui::MediaAnimationController>(this);
    this->mediaAnimationController->attachWidget(this->widget.get());

    gtk_scrolled_window_set_child(parent, this->widget.get());
    inputContext->connect(this->widget.get());

    this->repaintHandler = std::make_unique<RepaintHandler>(this);

    control->getZoomControl()->addZoomListener(this);

    gtk_widget_grab_focus(this->widget.get());

    this->cleanupTimeout = g_timeout_add_seconds(5, xoj::util::wrap_v<clearMemoryTimer>, this);

    this->appliedScrollSpace = currentScrollSpace();
    this->settingsSubscription = control->getSettings()->onChange(
            SettingsGroup::PageLook | SettingsGroup::ScrollSpace | SettingsGroup::PdfCache | SettingsGroup::Input,
            [this](SettingsGroup changed) { onSettingsChanged(changed); });

    this->editsSubscription = control->getEvents().subscribe([this](const xoj::events::ChangeSet& changes) {
        // Not getViewFor() for each of them: opening a document counts as an edit of all its pages
        for (const auto& view: this->viewPages) {
            if (view->hasSearchResults() && std::find(changes.editedPages.begin(), changes.editedPages.end(),
                                                      view->getPage()) != changes.editedPages.end()) {
                view->refreshSearchResults();
            }
        }
    });
}

auto XournalView::currentScrollSpace() const -> ScrollSpace {
    const Settings* settings = control->getSettings();
    return {settings->getAddVerticalSpace(),
            settings->getAddHorizontalSpace(),
            settings->getUnlimitedScrolling(),
            settings->getAddVerticalSpaceAmountAbove(),
            settings->getAddHorizontalSpaceAmountLeft(),
            settings->getAddVerticalSpaceAmountBelow(),
            settings->getAddHorizontalSpaceAmountRight()};
}

void XournalView::onSettingsChanged(SettingsGroup changed) {
    // The canvas may be gone while this object is still there
    if (!GTK_XOURNAL(this->widget.get())->layout) {
        return;
    }
    if (intersects(changed, SettingsGroup::PdfCache | SettingsGroup::Input)) {
        onSettingsChanged();
    }
    if (intersects(changed, SettingsGroup::Input)) {
        getHandRecognition()->reload();
    }
    if (intersects(changed, SettingsGroup::ScrollSpace)) {
        updateScrollSpace();
    }
    if (intersects(changed, SettingsGroup::PageLook)) {
        repaintCanvasOverlays();
    }
}

void XournalView::updateScrollSpace() {
    const ScrollSpace before = std::exchange(this->appliedScrollSpace, currentScrollSpace());
    const ScrollSpace& now = this->appliedScrollSpace;
    if (before == now) {
        return;
    }

    if (!now.unlimited &&
        (before.vertical != now.vertical || before.horizontal != now.horizontal || before.above != now.above ||
         before.left != now.left || before.below != now.below || before.right != now.right)) {
        layoutPages();
        const int xChange = (now.horizontal ? now.left : 0) - (before.horizontal ? before.left : 0);
        const int yChange = (now.vertical ? now.above : 0) - (before.vertical ? before.above : 0);
        getLayout()->scrollRelative(xChange, yChange);
    }

    if (before.unlimited != now.unlimited) {
        const auto visible = getLayout()->getVisibleRect();
        const int x = static_cast<int>(visible.width) - (before.horizontal ? before.left : 0);
        const int y = static_cast<int>(visible.height) - (before.vertical ? before.above : 0);
        layoutPages();
        getLayout()->scrollRelative(before.unlimited ? -x : x, before.unlimited ? -y : y);
    }
}

XournalView::~XournalView() {
    this->editsSubscription.reset();
    // While the page views are alive: what a gesture has taken out of the document goes back
    endGesturesHoldingElements();
    releaseSelection();
    if (this->mediaAnimationController) {
        this->mediaAnimationController->shutdown();
    }
    // GtkScrolledWindow can keep the canvas alive until the window is destroyed.
    // The widget may already have been disposed (its input then is gone).
    auto* xournalWidget = GTK_XOURNAL(this->widget.get());
    if (xournalWidget->input) {
        xournalWidget->input->disconnect();
    }
    // The widget can outlive this view: do not leave it with a dangling pointer to it
    xournalWidget->view = nullptr;
    g_signal_handlers_disconnect_by_data(this->widget.get(), this);
    // Destroy the page views before the controller: afterwards no RenderJob uses either, see Scheduler::removePage
    this->viewPages.clear();
    this->linkEditor.reset();
    this->mediaAnimationController.reset();
    this->preloadTimeout.cancel();
    this->preloadDeadlineUs = 0;
}

auto XournalView::clearMemoryTimer(XournalView* widget) -> gboolean {
    // Let the scroll-settle timer own cleanup while an adjustment burst is active.
    if (!widget->preloadTimeout) {
        widget->cleanupBufferCache();
    }
    return G_SOURCE_CONTINUE;
}

auto XournalView::preloadPagesTimer(XournalView* widget) -> gboolean {
    const gint64 now = g_get_monotonic_time();
    if (now < widget->preloadDeadlineUs) {
        const gint64 remainingMs = (widget->preloadDeadlineUs - now + 999) / 1000;
        const guint delayMs = static_cast<guint>(std::max<gint64>(1, remainingMs));
        widget->preloadTimeout.consume();
        widget->preloadTimeout = g_timeout_add(delayMs, xoj::util::wrap_v<preloadPagesTimer>, widget);
        return G_SOURCE_REMOVE;
    }

    widget->preloadTimeout.consume();
    widget->preloadDeadlineUs = 0;
    const auto generation = widget->preloadGeneration.load(std::memory_order_acquire);
    widget->preloadSurroundingPages(generation);
    if (widget->currentPage != npos && widget->currentPage < widget->viewPages.size() &&
        widget->control->getSettings()->isEagerPageCleanup()) {
        widget->cleanupBufferCache();
    }
    return G_SOURCE_REMOVE;
}

void XournalView::syncMediaAnimations() {
    if (this->mediaAnimationController) {
        this->mediaAnimationController->sync();
    }
}

auto XournalView::preloadVisiblePages(std::uint64_t generation) -> void {
    auto visiblePages = this->getLayout()->getVisiblePages();
    if (this->currentPage != npos &&
        std::find(visiblePages.begin(), visiblePages.end(), this->currentPage) == visiblePages.end()) {
        visiblePages.emplace_back(this->currentPage);
    }

    for (const size_t page: visiblePages) {
        if (page < this->viewPages.size() && !this->viewPages[page]->hasBuffer()) {
            this->viewPages[page]->rerenderPageForPreload(generation);
        }
    }
}

auto XournalView::preloadSurroundingPages(std::uint64_t generation) -> void {
    if (this->currentPage == npos || this->currentPage >= this->viewPages.size()) {
        return;
    }

    const auto& [pagesLower, pagesUpper] = preloadPageBounds(this->currentPage, this->viewPages.size());
    xoj_assert(pagesLower <= pagesUpper);

    const auto fates = this->enforceBufferBudget();
    auto queuePage = [this, generation, &fates](size_t page) {
        if (fates[page] != xoj::gui::PageBufferFate::DROP && this->viewPages[page]->needsRender()) {
            this->viewPages[page]->rerenderPageForPreload(generation);
        }
    };

    queuePage(this->currentPage);

    auto queueBefore = [this, pagesLower, queuePage] {
        for (size_t page = this->currentPage; page > pagesLower;) {
            --page;
            queuePage(page);
        }
    };
    auto queueAfter = [this, pagesUpper, queuePage] {
        for (size_t page = this->currentPage + 1; page < pagesUpper; ++page) {
            queuePage(page);
        }
    };

    if (this->preloadDirection < 0) {
        queueBefore();
        queueAfter();
    } else {
        queueAfter();
        queueBefore();
    }
}

auto XournalView::schedulePreloadPages() -> void {
    if (this->currentPage == npos || this->currentPage >= this->viewPages.size()) {
        this->preloadTimeout.cancel();
        this->preloadDeadlineUs = 0;
        return;
    }

    this->preloadDeadlineUs = g_get_monotonic_time() + static_cast<gint64>(PRELOAD_DEBOUNCE_MILLISECONDS) * 1000;
    if (!this->preloadTimeout) {
        this->preloadTimeout = g_timeout_add(PRELOAD_DEBOUNCE_MILLISECONDS, xoj::util::wrap_v<preloadPagesTimer>, this);
    }
}

auto XournalView::scrollChanged() -> void {
    const auto generation = this->preloadGeneration.fetch_add(1, std::memory_order_release) + 1;
    this->control->getScheduler()->cancelStalePreloadPages(generation);
    this->syncMediaAnimations();
    // Every page scrolled past got a buffer: do not let them add up until the timers run
    this->enforceBufferBudget();
    this->preloadVisiblePages(generation);
    this->schedulePreloadPages();
}

auto XournalView::enforceBufferBudget() -> std::vector<xoj::gui::PageBufferFate> {
    std::vector<xoj::gui::PageBufferFate> fates(this->viewPages.size(), xoj::gui::PageBufferFate::KEEP);
    if (this->currentPage == npos || this->currentPage >= this->viewPages.size()) {
        return fates;
    }
    const auto [pagesLower, pagesUpper] = this->preloadPageBounds(this->currentPage, this->viewPages.size());

    // Only the pages which have a buffer or may get one
    std::vector<size_t> indices;
    std::vector<xoj::gui::PageBufferCost> costs;
    for (size_t i = 0; i < this->viewPages.size(); i++) {
        const auto& page = this->viewPages[i];
        const bool isPreload = pagesLower <= i && i < pagesUpper;
        const bool exempt = i == this->currentPage || page->isVisible();
        const bool loaded = page->hasBuffer();
        if (!isPreload && !exempt && !loaded) {
            continue;
        }
        const bool ahead = (i > this->currentPage) == (this->preloadDirection > 0);
        const size_t offset = i > this->currentPage ? i - this->currentPage : this->currentPage - i;
        // Alternating, the direction of the scrolling first; pages out of the preload range after all those in it
        size_t distance = 2 * offset - (ahead && offset > 0 ? 1 : 0);
        if (!isPreload) {
            distance += 2 * this->viewPages.size();
        }
        const auto memory = page->getBufferMemory();
        indices.push_back(i);
        costs.push_back({memory.buffer, memory.textures, distance, exempt});
    }

    const auto planned = xoj::gui::planPageBuffers(costs, this->pageBufferBudget);
    for (size_t n = 0; n < indices.size(); n++) {
        fates[indices[n]] = planned[n];
        auto& page = this->viewPages[indices[n]];
        if (planned[n] == xoj::gui::PageBufferFate::DROP && page->hasBuffer()) {
            page->tryDeleteViewBuffer();
        } else if (planned[n] == xoj::gui::PageBufferFate::KEEP_WITHOUT_TEXTURES && costs[n].textureBytes > 0) {
            page->clearTextureCache();
        }
    }
    return fates;
}

auto XournalView::cleanupBufferCache() -> void {
    if (this->currentPage == npos || this->currentPage >= this->viewPages.size()) {
        return;
    }

    const auto& [pagesLower, pagesUpper] = this->preloadPageBounds(this->currentPage, this->viewPages.size());
    xoj_assert(pagesLower <= pagesUpper);

    this->enforceBufferBudget();

    std::unordered_set<size_t> retainedPdfPages;

    for (size_t i = 0; i < this->viewPages.size(); i++) {
        auto&& page = this->viewPages[i];
        const bool isPreload = pagesLower <= i && i < pagesUpper;
        const bool shouldRetain = isPreload || page->isVisible();

        if (shouldRetain) {
            const size_t pdfPageNo = page->getPage()->getPdfPageNr();
            if (pdfPageNo != npos) {
                retainedPdfPages.insert(pdfPageNo);
            }
            continue;
        } else if (page->hasBuffer()) {
            page->tryDeleteViewBuffer();
        }
    }

    if (this->cache) {
        this->cache->evictAllExcept(retainedPdfPages);
    }
}

auto XournalView::getCurrentPage() const -> size_t { return currentPage; }

const int scrollKeySize = 30;

void XournalView::beginColorPick() {
    this->pickingColor = true;
    getCursor()->setPickingColor(true);
}

void XournalView::releaseAltColorPick() {
    if (pickingWithAlt) {
        pickingWithAlt = false;
        cancelColorPick();
    }
}

void XournalView::cancelColorPick() {
    this->pickingColor = false;
    getCursor()->setPickingColor(false);
    if (pickLoupe) {
        pickLoupe->hide();
    }
}

xoj::util::CairoSurfaceSPtr XournalView::renderPixels(const xoj::util::Point<double>& layoutPos, int n) const {
    XojPageView* page = getLayout()->getPageViewAt(round_cast<int>(layoutPos.x), round_cast<int>(layoutPos.y));
    if (!page) {
        return nullptr;
    }
    const auto origin = page->getPixelPosition();
    const double relX = std::floor(layoutPos.x) - origin.x - n / 2;
    const double relY = std::floor(layoutPos.y) - origin.y - n / 2;
    const double zoom = getZoom();

    // Sample directly from the cached page buffer when available; fall back to DocumentView only when unbuffered.
    xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, n, n), xoj::util::adopt);
    xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
    if (!page->sampleBufferPixels(cr.get(), relX, relY, zoom)) {
        cairo_translate(cr.get(), -relX, -relY);
        cairo_scale(cr.get(), zoom, zoom);
        DocumentView view;
        xoj::view::PdfPart pdf;
        const auto hidden = page->hiddenElements();  // as the canvas shows it
        view.setHidden(hidden.get());
        Document& doc = *getDocument();
        // Always drawn: nobody else changes the page while the UI thread is here
        (void)xoj::drawWithPdf(
                doc, getCache(), pdf, [&] { return xoj::view::PdfPartRequest::of(*page->getPage(), cr.get()); },
                [&] { view.drawPage(page->getPage(), cr.get(), false, xoj::view::backgroundWithPdf(pdf)); });
    } else if (this->mediaAnimationController) {
        cairo_save(cr.get());
        cairo_translate(cr.get(), -relX, -relY);
        cairo_scale(cr.get(), zoom, zoom);
        const bool fadeOut = getControl()->getToolHandler()->activeCanvasTool().fadesSilentElements();
        this->mediaAnimationController->paintPageOverlays(page, cr.get(), fadeOut);
        cairo_restore(cr.get());
    }
    cairo_surface_flush(surface.get());
    return surface;
}

void XournalView::updateColorPickLoupe(const xoj::util::Point<double>& widgetPos,
                                       const xoj::util::Point<double>& layoutPos) {
    GtkWidget* overlay = gtk_widget_get_ancestor(getWidget(), GTK_TYPE_OVERLAY);
    if (!overlay) {
        return;
    }
    auto pixels = renderPixels(layoutPos, ColorPickLoupe::GRID);
    if (!pixels) {
        if (pickLoupe) {
            pickLoupe->hide();
        }
        return;
    }
    if (!pickLoupe) {
        pickLoupe = std::make_unique<ColorPickLoupe>(GTK_OVERLAY(overlay));
    }
    graphene_point_t in = GRAPHENE_POINT_INIT(static_cast<float>(widgetPos.x), static_cast<float>(widgetPos.y));
    graphene_point_t out;
    if (!gtk_widget_compute_point(getWidget(), overlay, &in, &out)) {
        return;
    }
    pickLoupe->show({double(out.x), double(out.y)}, std::move(pixels));
}

std::optional<Color> XournalView::sampleColorAt(const xoj::util::Point<double>& layoutPos) const {
    auto surface = renderPixels(layoutPos, 1);
    if (!surface) {
        return std::nullopt;
    }
    const auto* px = reinterpret_cast<const uint32_t*>(cairo_image_surface_get_data(surface.get()));
    const uint32_t argb = *px;
    const uint32_t a = argb >> 24;
    if (a == 0) {
        return std::nullopt;
    }
    // Un-premultiply (the page background is opaque, so this is normally the identity)
    auto un = [a](uint32_t c) { return std::min<uint32_t>(255, (c * 255 + a / 2) / a); };
    return Color(static_cast<uint8_t>(un((argb >> 16) & 0xFF)), static_cast<uint8_t>(un((argb >> 8) & 0xFF)),
                 static_cast<uint8_t>(un(argb & 0xFF)));
}

void XournalView::finishColorPick(const xoj::util::Point<double>& layoutPos) {
    cancelColorPick();
    if (pickingWithAlt) {
        beginColorPick();  // Alt is still held: keep picking until it is released
    }
    auto picked = sampleColorAt(layoutPos);
    if (!picked) {
        return;
    }
    Control* ctrl = getControl();
    auto* actions = ctrl->getActionDatabase();
    if (!actions->isActionEnabled(Action::TOOL_COLOR)) {
        ctrl->getToolController().selectTool(TOOL_PEN);  // The current tool has no color: pick it up with the pen
    }
    actions->fireChangeActionState(Action::TOOL_COLOR, *picked);
    char text[32];
    g_snprintf(text, sizeof text, "#%02X%02X%02X", picked->red, picked->green, picked->blue);
    const std::string msg = std::string(_("Color picked")) + " " + text;
    xoj::gui::showToast(ctrl->getWindow()->getToastOverlay(), msg, 2);
}

bool XournalView::canArmAltColorPick(const KeyEvent& event) const {
    if ((event.keyval != GDK_KEY_Alt_L && event.keyval != GDK_KEY_Alt_R) || this->pickingColor ||
        (event.state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK)) || control->getTextEditor() || getSelection() != nullptr) {
        return false;
    }
    if (hasActiveInput()) {
        return false;
    }
    const ToolHandler* toolHandler = control->getToolHandler();
    if (!toolHandler->hasCapability(TOOL_CAP_COLOR)) {
        return false;
    }
    return toolHandler->activeCanvasTool().altPicksColor(toolHandler->getDrawingType());
}

auto XournalView::onKeyPressEvent(const KeyEvent& event) -> bool {
    if (canArmAltColorPick(event)) {
        // Like Photoshop: Alt turns a drawing tool into the eyedropper for as long as it is held
        pickingWithAlt = true;
        beginColorPick();
        return false;
    }
    if (this->pickingColor && event.keyval == GDK_KEY_Escape) {
        pickingWithAlt = false;
        cancelColorPick();
        return true;
    }
    size_t p = getCurrentPage();
    if (p != npos && p < this->viewPages.size()) {
        auto& v = this->viewPages[p];
        if (v->onKeyPressEvent(event)) {
            return true;
        }
    }

    if (auto* selection = getSelection(); selection && selection->onModifierKeyEvent(event, true)) {
        return true;
    }

    auto keyval = event.keyval;
    auto state = event.state;
    if (keyval == GDK_KEY_Escape) {
        if (auto* tool = getControl()->getWindow()->getPdfToolbox(); tool->hasSelection()) {
            tool->userCancelSelection();
            return true;
        }
        if (auto* selection = getSelection(); selection) {
            if (selection->cancelDrag()) {
                return true;  // Escape ends the drag; the selection stays
            }
            clearSelection();
            return true;
        }
    }

    // The keys of added commands come after text and input editing but before built-in navigation. While a text is
    // edited, they are letters or move the cursor.
    if (!control->getTextEditor() && control->getCommands().handleKey(event)) {
        return true;
    }

    if (auto* tool = getControl()->getWindow()->getPdfToolbox(); tool->hasSelection()) {
        if ((keyval == GDK_KEY_c && state == GDK_CONTROL_MASK) || keyval == GDK_KEY_Copy) {
            // Shortcut to get selected PDF text.
            tool->copyTextToClipboard();
            return true;
        }
    }

    if (auto* selection = getSelection(); selection) {
        if (state == GDK_CONTROL_MASK && (keyval == GDK_KEY_equal || keyval == GDK_KEY_KP_Add ||
                                          keyval == GDK_KEY_minus || keyval == GDK_KEY_KP_Subtract)) {
            const bool increase = keyval == GDK_KEY_equal || keyval == GDK_KEY_KP_Add;
            selection->scaleSelection(increase ? KEYBOARD_SCALE_STEP : 1.0 / KEYBOARD_SCALE_STEP);
            return true;
        }

        int d = REGULAR_MOVE_AMOUNT;
        if (state == GDK_ALT_MASK) {
            d = SMALL_MOVE_AMOUNT;
        } else if (state == GDK_SHIFT_MASK) {
            d = LARGE_MOVE_AMOUNT;
        }

        int xdir = 0;
        int ydir = 0;
        if (keyval == GDK_KEY_Left) {
            xdir = -1;
        } else if (keyval == GDK_KEY_Up) {
            ydir = -1;
        } else if (keyval == GDK_KEY_Right) {
            xdir = 1;
        } else if (keyval == GDK_KEY_Down) {
            ydir = 1;
        }
        if (xdir != 0 || ydir != 0) {
            selection->moveSelection(d * xdir, d * ydir, /*addMoveUndo=*/true);
            selection->ensureWithinVisibleArea();
            return true;
        }
    }

    if (auto* geom = GTK_XOURNAL(widget.get())->input->getGeometryToolInputHandler(); geom && geom->keyPressed(event)) {
        return true;
    }

    // Esc with nothing left to dismiss (popovers, text editing, selections and shape drawing took it before) returns
    // to the default tool.
    if (keyval == GDK_KEY_Escape && !(state & gtk_accelerator_get_default_mod_mask())) {
        control->getToolController().selectDefaultTool();
        return true;
    }

    // Use the physical modifiers here so a consumed Shift/AltGr cannot trigger bare tool keys.
    const auto modifiers = event.sourceEvent ? gdk_event_get_modifier_state(event.sourceEvent) : state;
    if (xoj::keys::handleBareKey(control, keyval, modifiers, false,
                                 event.sourceEvent ? gdk_key_event_get_keycode(event.sourceEvent) : 0)) {
        return true;
    }

    Layout* layout = this->getLayout();

    if (!state) {
        if (keyval == GDK_KEY_Page_Down || keyval == GDK_KEY_KP_Page_Down) {
            control->getScrollHandler()->goToNextPage();
            return true;
        }
        if (keyval == GDK_KEY_Page_Up || keyval == GDK_KEY_KP_Page_Up) {
            control->getScrollHandler()->goToPreviousPage();
            return true;
        }
    }

    if (keyval == GDK_KEY_space && !(state & (GDK_CONTROL_MASK | GDK_ALT_MASK))) {
        this->spacePanHeld = true;
        getCursor()->setTemporaryHand(true);
        return true;
    }

    // Numeric keypad always navigates by page
    if (keyval == GDK_KEY_KP_Up) {
        this->pageRelativeXY(0, -1);
        return true;
    }

    if (keyval == GDK_KEY_KP_Down) {
        this->pageRelativeXY(0, 1);
        return true;
    }

    if (keyval == GDK_KEY_KP_Left) {
        this->pageRelativeXY(-1, 0);
        return true;
    }

    if (keyval == GDK_KEY_KP_Right) {
        this->pageRelativeXY(1, 0);
        return true;
    }


    if (keyval == GDK_KEY_Up || keyval == GDK_KEY_k || keyval == GDK_KEY_K) {
        if (layout->isPresentationMode()) {
            control->getScrollHandler()->goToPreviousPage();
            return true;
        }

        if (state == GDK_SHIFT_MASK) {
            this->pageRelativeXY(0, -1);
            return true;
        }
        if (!state) {
            layout->scrollRelative(0, -scrollKeySize);
            return true;
        }
    }

    if (keyval == GDK_KEY_Down || keyval == GDK_KEY_j || keyval == GDK_KEY_J) {
        if (layout->isPresentationMode()) {
            control->getScrollHandler()->goToNextPage();
            return true;
        }

        if (state == GDK_SHIFT_MASK) {
            this->pageRelativeXY(0, 1);
            return true;
        }
        if (!state) {
            layout->scrollRelative(0, scrollKeySize);
            return true;
        }
    }

    if (keyval == GDK_KEY_Left || keyval == GDK_KEY_h) {
        if (state == GDK_SHIFT_MASK) {
            this->pageRelativeXY(-1, 0);
            return true;
        }
        if (!state) {
            if (layout->isPresentationMode()) {
                control->getScrollHandler()->goToPreviousPage();
            } else {
                layout->scrollRelative(-scrollKeySize, 0);
            }
            return true;
        }
    }

    if (keyval == GDK_KEY_Right || keyval == GDK_KEY_l) {
        if (state == GDK_SHIFT_MASK) {
            this->pageRelativeXY(1, 0);
            return true;
        }

        if (!state) {
            if (layout->isPresentationMode()) {
                control->getScrollHandler()->goToNextPage();
            } else {
                layout->scrollRelative(scrollKeySize, 0);
            }
            return true;
        }
    }

    if (keyval == GDK_KEY_End || keyval == GDK_KEY_KP_End) {
        control->getScrollHandler()->goToLastPage();
        return true;
    }

    if (keyval == GDK_KEY_Home || keyval == GDK_KEY_KP_Home) {
        control->getScrollHandler()->goToFirstPage();
        return true;
    }

    return false;
}

auto XournalView::getRepaintHandler() const -> RepaintHandler* { return this->repaintHandler.get(); }

void XournalView::releaseSpacePan() {
    this->spacePanHeld = false;
    getCursor()->setTemporaryHand(false);
}

auto XournalView::onKeyReleaseEvent(const KeyEvent& event) -> bool {
    if (event.keyval == GDK_KEY_Alt_L || event.keyval == GDK_KEY_Alt_R) {
        releaseAltColorPick();
    }
    if (event.keyval == GDK_KEY_space && this->spacePanHeld) {
        releaseSpacePan();
        return true;
    }
    size_t p = getCurrentPage();
    if (p != npos && p < this->viewPages.size()) {
        auto& v = this->viewPages[p];
        if (v->onKeyReleaseEvent(event)) {
            return true;
        }
    }

    if (auto* selection = getSelection(); selection && selection->onModifierKeyEvent(event, false)) {
        return true;
    }

    return false;
}

void XournalView::onSettingsChanged() {
    if (this->cache) {
        this->cache->updateSettings(control->getSettings());
    }
    if (this->widget && GTK_XOURNAL(this->widget.get())->input) {
        GTK_XOURNAL(this->widget.get())->input->invalidateDeviceCache();
    }
    this->syncMediaAnimations();
}

void XournalView::editLink(const XojPageView& view, const Rectangle<double>& area, xoj::LinkEditor::Request request) {
    if (!this->linkEditor) {
        this->linkEditor = std::make_unique<xoj::LinkEditor>(this->widget.get(), this->control->getDocument(),
                                                             [this]() { requestFocus(); });
    }
    {
        std::shared_lock lock(*this->control->getDocument());
        const size_t pageNo = this->control->getDocument()->indexOf(view.getPage());
        request.currentPage = pageNo == npos ? 0 : pageNo;
    }
    request.open = [control = this->control](const LinkTarget& target) {
        LinkFollower follower(control);
        target.follow(follower);
    };
    const auto pointingTo = view.toWidgetCoordinates(area);
    // Next to the visible part: the rest may be far outside of the window
    const double width = gtk_widget_get_width(this->widget.get());
    const double height = gtk_widget_get_height(this->widget.get());
    const double left = std::clamp(pointingTo.x, 0.0, width);
    const double top = std::clamp(pointingTo.y, 0.0, height);
    const GdkRectangle visible{round_cast<int>(left), round_cast<int>(top),
                               round_cast<int>(std::clamp(pointingTo.x + pointingTo.width, 0.0, width) - left),
                               round_cast<int>(std::clamp(pointingTo.y + pointingTo.height, 0.0, height) - top)};
    this->linkEditor->edit(visible, std::move(request));
}

void XournalView::repaintCanvasOverlays() {
    for (auto& page: this->viewPages) {
        page->refreshLinkMarks();
        page->repaintPage();
    }
    repaintSelection(true);
    if (this->widget) {
        gtk_widget_queue_draw(this->widget.get());
    }
}

// send the focus back to the appropriate widget
void XournalView::requestFocus() { gtk_widget_grab_focus(this->widget.get()); }

auto XournalView::searchTextOnPage(const std::string& text, size_t pageNumber, size_t index, size_t* occurrences,
                                   XojPdfRectangle* matchRect) -> bool {
    if (pageNumber == npos || pageNumber >= this->viewPages.size()) {
        return false;
    }
    auto& v = this->viewPages[pageNumber];

    return v->searchTextOnPage(text, index, occurrences, matchRect);
}

void XournalView::forceUpdatePagenumbers() {
    size_t p = this->currentPage;
    this->currentPage = npos;

    control->firePageSelected(p);
}

auto XournalView::getViewFor(size_t pageNr) const -> XojPageView* {
    if (pageNr == npos || pageNr >= this->viewPages.size()) {
        return nullptr;
    }
    return this->viewPages[pageNr].get();
}

auto XournalView::getViewFor(const PageRef& page) const -> XojPageView* {
    if (!page) {
        return nullptr;
    }
    for (const auto& vp: this->viewPages) {
        if (vp && vp->getPage() == page) {
            return vp.get();
        }
    }
    return nullptr;
}

void XournalView::pageSelected(size_t page) {
    if (this->currentPage == page && this->lastSelectedPage == page) {
        return;
    }

    if (page != npos && this->currentPage != npos && page != this->currentPage) {
        this->preloadDirection = page > this->currentPage ? 1 : -1;
    }

    control->getWindow()->getPdfToolbox()->userCancelSelection();

    if (this->lastSelectedPage != npos && this->lastSelectedPage < this->viewPages.size()) {
        this->viewPages[this->lastSelectedPage]->setSelected(false);
    }

    endTextAllPages();

    this->currentPage = page;

    size_t pdfPage = npos;

    if (page != npos && page < viewPages.size()) {
        auto& vp = viewPages[page];
        vp->setSelected(true);
        lastSelectedPage = page;
        pdfPage = vp->getPage()->getPdfPageNr();
    }

    control->updatePageNumbers(currentPage, pdfPage);

    control->getPageController().updateBackgroundSizeButton();

    if (auto* layout = this->getLayout(); layout && layout->isPresentationMode() && page != npos &&
                                          page < viewPages.size() && layout->getPresentedPage() != page) {
        layout->setPresentedPage(page);
        if (auto* zoom = control->getZoomControl(); zoom && zoom->isZoomPresentationMode()) {
            zoom->updateZoomPresentationValue(page);
        }
    }

    // Keep pages entering the viewport responsive. Defer surrounding preloads until scrolling settles so the
    // background renderer does not spend the scroll burst on pages which are already stale.
    this->scrollChanged();
}

auto XournalView::getControl() const -> Control* { return control; }

void XournalView::scrollTo(size_t pageNo, XojPdfRectangle rect) {
    if (pageNo >= this->viewPages.size()) {
        return;
    }

    Layout* layout = this->getLayout();
    const bool presentationMode = layout->isPresentationMode();
    if (presentationMode) {
        // Update the single-page LayoutMapper and presentation zoom to pageNo before reading geometry.
        control->firePageSelected(pageNo);
    } else if (auto* zoom = control->getZoomControl(); zoom && zoom->isZoomFitMode()) {
        // Fit the target page's width before reading its coordinates, so the zoom change does not move it afterwards.
        zoom->updateZoomFitValue(pageNo);
    }

    double zoom = getZoom();

    // Make sure it is visible
    auto p = layout->getPixelCoordinatesOfEntry(pageNo);

    int x = p.x + round_cast<int>(rect.x1 * zoom);
    int y = p.y + round_cast<int>(rect.y1 * zoom);
    int width;
    int height;
    if (rect.x2 == -1 || rect.y2 == -1) {
        auto& v = this->viewPages[pageNo];
        width = v->getDisplayWidth();
        height = v->getDisplayHeight();
    } else {
        width = round_cast<int>((rect.x2 - rect.x1) * zoom);
        height = round_cast<int>((rect.y2 - rect.y1) * zoom);
    }

    if (presentationMode && rect.x2 == -1 && rect.y2 == -1) {
        // Presentation: the page sits in the exact center of the window, never glued to the top or bottom edge
        layout->centerRectInView(x, y, width, height);
    } else {
        // Clear of the floating palette, also if the page is wider than the window
        const int inset = layout->getLeftInset();
        layout->ensureRectIsVisible(x - inset, y, width + inset, height);
    }

    // Select the page
    control->firePageSelected(pageNo);
}


void XournalView::pageRelativeXY(int offCol, int offRow) {
    Layout* layout = this->getLayout();
    auto optionalPageIndex = layout->getPageWithRelativePosition(getCurrentPage(), offCol, offRow);
    if (optionalPageIndex) {
        this->scrollTo(*optionalPageIndex);
    }
}


void XournalView::endTextAllPages(XojPageView* except) const {
    for (auto& v: this->viewPages) {
        if (except != v.get()) {
            v->endText();
        }
    }
}

void XournalView::endLinkAllPages(XojPageView* except) const {
    for (auto& v: this->viewPages) {
        if (except != v.get()) {
            v->endLink();
        }
    }
}

void XournalView::endSplineAllPages() const {
    for (auto& v: this->viewPages) {
        v->endSpline();
    }
}

bool XournalView::hasActiveInput() const {
    return this->widget && GTK_XOURNAL(this->widget.get())->input &&
           GTK_XOURNAL(this->widget.get())->input->hasActiveInput();
}

void XournalView::cancelActiveToolInput() const {
    if (auto* selection = getSelection()) {
        selection->cancelDrag();  // a tool change ends a drag of the selection too
    }
    if (this->widget && GTK_XOURNAL(this->widget.get())->input) {
        GTK_XOURNAL(this->widget.get())->input->cancelActiveToolInput();
    }
    for (auto& v: this->viewPages) {
        v->cancelActiveToolInput();
    }
}

void XournalView::dropGesturesOf(const xoj::canvastool::CanvasTool& tool) const {
    for (auto& v: this->viewPages) {
        v->dropGesturesOf(tool);
    }
}

bool XournalView::hasGestureHoldingElements() const {
    return std::any_of(this->viewPages.begin(), this->viewPages.end(),
                       [](const auto& v) { return v->gestureHoldsElements(); });
}

bool XournalView::hasRunningGesture() const {
    return std::any_of(this->viewPages.begin(), this->viewPages.end(),
                       [](const auto& v) { return v->hasRunningGesture(); });
}

void XournalView::endGesturesHoldingElements() const {
    if (hasGestureHoldingElements()) {
        cancelActiveToolInput();
    }
}

void XournalView::resetShapeRecognizers() const {
    for (auto& v: this->viewPages) {
        v->resetShapeRecognizer();
    }
}

void XournalView::getPasteTarget(double& x, double& y) const {
    size_t pageNo = getCurrentPage();
    if (pageNo == npos) {
        return;
    }

    if (auto rect = getVisibleRect(pageNo)) {
        x = rect->x + rect->width / 2;
        y = rect->y + rect->height / 2;
    }
}

auto XournalView::getVisibleRect(size_t page) const -> std::optional<Rectangle<double>> {
    if (page == npos || page >= this->viewPages.size()) {
        return std::nullopt;
    }
    auto& p = this->viewPages[page];

    return getVisibleRect(p.get());
}

auto XournalView::getVisibleRect(const XojPageView* redrawable) const -> std::optional<Rectangle<double>> {
    return gtk_xournal_get_visible_area(this->widget.get(), redrawable);
}

void XournalView::recreatePdfCache() {
    std::shared_ptr<PdfCache> fresh;

    Document* doc = control->getDocument();
    doc->lock_shared();
    if (doc->getPdfPageCount() != 0) {
        fresh = std::make_shared<PdfCache>(doc->getPdfDocument(), control->getSettings());
    }
    doc->unlock_shared();

    setCache(std::move(fresh));
}

void XournalView::setCache(std::shared_ptr<PdfCache> fresh) {
    std::lock_guard lock(this->cacheMutex);
    this->cache.swap(fresh);
}

/**
 * @return Helper class for Touch specific fixes
 */
auto XournalView::getHandRecognition() const -> HandRecognition* {
    return GTK_XOURNAL(widget.get())->input->getHandRecognition();
}

/**
 * @return Scrollbars
 */
auto XournalView::getScrollHandling() const -> ScrollHandling* { return scrollHandling; }

auto XournalView::getWidget() const -> GtkWidget* { return widget.get(); }

void XournalView::ensureRectIsVisible(int x, int y, int width, int height) {
    Layout* layout = this->getLayout();
    layout->ensureRectIsVisible(x, y, width, height);
}

void XournalView::allocateCanvas(int width, int height) { getLayout()->recomputeCenteringPadding(width, height); }

void XournalView::zoomChanged() {
    ZoomControl* zoom = control->getZoomControl();
    {
        Layout::DelayUpdateGuard guard(*this->getLayout(), /*fullRepaint=*/true);
        this->getLayout()->recomputeCenteringPadding();

        if (zoom->isZoomPresentationMode()) {
            scrollTo(this->getCurrentPage());
        } else if (zoom->isZoomSequenceActive()) {
            auto pos = zoom->getScrollPositionAfterZoom();
            Layout* layout = this->getLayout();
            layout->scrollAbs(pos.x, pos.y);
        }

        this->lastSelectionPaintBounds.reset();
    }

    // Updates the Eraser's cursor icon in order to make it as big as the erasing area
    control->getCursor()->updateCursor();

    // if we changed the zoom of the page, we should hide the pdf floating toolbox
    // and if user clicked the selection again, the floating toolbox shows again
    control->getWindow()->getPdfToolbox()->hide();

    this->control->getScheduler()->blockRerenderZoom();

    this->syncMediaAnimations();
}

void XournalView::pageSizeChanged(size_t page) {
    layoutPages();
    this->syncMediaAnimations();
    if (page != npos && page < this->viewPages.size()) {
        this->viewPages[page]->forgetSearchResults();
        this->viewPages[page]->rerenderPage(/* sizeChanged */ true);
    }
}

void XournalView::pageChanged(size_t page) {
    this->syncMediaAnimations();
    if (page != npos && page < this->viewPages.size()) {
        this->viewPages[page]->forgetSearchResults();
        this->viewPages[page]->rerenderPage();
    }
}

void XournalView::retirePageView(XojPageView& view) {
    view.abandonGesture();
    if (auto* input = GTK_XOURNAL(this->widget.get())->input) {
        input->onPageViewRemoved(&view);
    }
    if (EditSelection* sel = getSelection(); sel && (sel->getView() == &view || sel->getSourceView() == &view)) {
        clearSelection();
    }
    if (this->mediaAnimationController) {
        this->mediaAnimationController->onPageViewRemoved(&view);
    }
    this->control->onPageViewRemoved(&view);
}

void XournalView::pageDeleted(size_t page) {
    // The selection of a page is held back while pages are announced: with several, ours is the newer number
    const size_t currentPageNo = this->pageAfterDeletion.value_or(control->getCurrentPageNo());

    if (page < viewPages.size()) {
        retirePageView(*viewPages[page]);

        // Hold off the render lane while viewPages shifts and Layout::recalculate() rebuilds pc.mapper
        // so background RenderJobs never read a partially shifted or null slot in viewPages.
        XournalScheduler* scheduler = this->control->getScheduler();
        scheduler->lockRenderLane();

        viewPages.erase(begin(viewPages) + static_cast<long>(page));
        if (this->lastSelectedPage == page) {
            this->lastSelectedPage = npos;
        } else if (this->lastSelectedPage != npos && this->lastSelectedPage > page) {
            --this->lastSelectedPage;
        }
        layoutPages();

        scheduler->unlockRenderLane();
    } else {
        layoutPages();
    }

    // Not scrolled to yet: the zoom, which may fit the page's width, follows the selection only after this
    this->pageAfterDeletion = currentPageNo > page ? currentPageNo - 1 : currentPageNo;
    this->syncMediaAnimations();
}

void XournalView::pageListChanged() {
    const auto page = std::exchange(this->pageAfterDeletion, std::nullopt);
    if (page && !this->viewPages.empty()) {
        // The page which has the place of the one shown, or the last one if there is none
        control->getScrollHandler()->scrollToPage(std::min(*page, this->viewPages.size() - 1));
    }
}

void XournalView::pageMoved(size_t oldPos, size_t newPos) {
    if (oldPos == newPos || oldPos >= viewPages.size() || newPos >= viewPages.size()) {
        return;
    }

    XournalScheduler* scheduler = this->control->getScheduler();
    scheduler->lockRenderLane();

    auto moved = std::move(viewPages[oldPos]);
    if (oldPos < newPos) {
        for (size_t i = oldPos; i < newPos; ++i) {
            viewPages[i] = std::move(viewPages[i + 1]);
        }
    } else {
        for (size_t i = oldPos; i > newPos; --i) {
            viewPages[i] = std::move(viewPages[i - 1]);
        }
    }
    viewPages[newPos] = std::move(moved);
    if (this->lastSelectedPage != npos) {
        this->lastSelectedPage = pageNumberAfterMove(this->lastSelectedPage, oldPos, newPos);
    }
    layoutPages();

    scheduler->unlockRenderLane();
    this->syncMediaAnimations();
}

auto XournalView::getTextEditor() const -> TextEditor* {
    for (auto&& page: viewPages) {
        if (page->getTextEditor()) {
            return page->getTextEditor();
        }
    }

    return nullptr;
}

auto XournalView::getCache() const -> std::shared_ptr<PdfCache> {
    std::lock_guard lock(this->cacheMutex);
    return this->cache;
}

void XournalView::pageInserted(size_t number, const PageRef& page) {
    auto pageView = std::make_unique<XojPageView>(this, page);

    XournalScheduler* scheduler = this->control->getScheduler();
    scheduler->lockRenderLane();
    viewPages.insert(begin(viewPages) + as_signed(number), std::move(pageView));
    if (this->lastSelectedPage != npos && this->lastSelectedPage >= number) {
        ++this->lastSelectedPage;
    }

    layoutPages();
    // check which pages are visible and select the most visible page
    Layout* layout = this->getLayout();
    layout->updateVisibility();
    this->syncMediaAnimations();
    scheduler->unlockRenderLane();
}

auto XournalView::getZoom() const -> double { return control->getZoomControl()->getZoom(); }

auto XournalView::getDpiScaleFactor() const -> int { return gtk_widget_get_scale_factor(widget.get()); }

/// The shape style row follows the selection
static void notifyShapeStyleChanged(Control* control) { control->getStyleBarController()->notifyChanged(); }

void XournalView::clearSelection() {
    if (control->getWindow()) {
        auto* toolbox = control->getWindow()->getPdfToolbox();
        if (!toolbox->hasSelection()) {
            toolbox->hide();
        }
    }
    releaseSelection();

    getCursor()->setMouseSelectionType(CURSOR_SELECTION_NONE);
    control->getToolHandler()->setSelectionEditTools(false, false, false, false);
    notifyShapeStyleChanged(control);
    this->syncMediaAnimations();
}

void XournalView::releaseSelection() {
    if (const std::unique_ptr<EditSelection> sel{getSelection()}) {
        sel->cancelDrag();
        const Range oldBounds = sel->getPaintBoundsInView();
        this->lastSelectionPaintBounds =
                this->lastSelectionPaintBounds ? this->lastSelectionPaintBounds->unite(oldBounds) : oldBounds;
        GTK_XOURNAL(widget.get())->selection = nullptr;
        // From now on the page shows the elements itself
        sel->getSourceView()->rerenderRange(sel->getArea());
        repaintSelection(true);
        control->getEvents().note(xoj::events::Event::SELECTION);
    }

    control->setClipboardHandlerSelection(nullptr);
}

void XournalView::deleteSelection(EditSelection* sel) {
    if (sel == nullptr) {
        sel = getSelection();
    }

    if (sel) {
        if (sel->removeHoveredHandle()) {
            return;
        }
        // As they were before a drag, if one is running
        EditRecorder edit(*control->getDocument());
        const auto elements = sel->getElementsView().clone();
        std::string text = xoj::undo::deleteText({elements.begin(), elements.end()});
        sel->takeElementsOff(edit);
        control->getUndoRedoHandler()->addUndoAction(edit.finish(std::move(text)));

        clearSelection();

        repaintSelection(true);
    }
}

void XournalView::setSelection(EditSelection* selection) {
    clearSelection();
    if (!selection) {
        return;
    }

    GTK_XOURNAL(this->widget.get())->selection = selection;
    // From now on the selection shows the elements, and the page leaves them out
    selection->getSourceView()->rerenderRange(selection->getArea());
    control->getEvents().note(xoj::events::Event::SELECTION);
    control->setClipboardHandlerSelection(getSelection());
    syncSelectionEditTools();
    repaintSelection();
    this->syncMediaAnimations();
}

void XournalView::syncSelectionEditTools() {
    EditSelection* selection = getSelection();
    if (!selection) {
        control->getToolHandler()->setSelectionEditTools(false, false, false, false);
        notifyShapeStyleChanged(control);
        return;
    }

    // A command is there if it changes at least one of the elements
    namespace name = xoj::kinds::name;
    using xoj::kinds::Offer;
    bool canChangeSize = false;
    bool canChangeColor = false;
    bool canChangeFill = false;
    bool canChangeLineStyle = false;
    xoj::kinds::PropertyLookup color(name::COLOR), textColor(name::TEXT_COLOR), width(name::LINE_WIDTH),
            fill(name::FILL), fillOpacity(name::FILL_OPACITY), lineStyle(name::LINE_STYLE);
    for (const Element* e: selection->getElementsView()) {
        const auto offered = [e](xoj::kinds::PropertyLookup& lookup) {
            const auto* p = lookup.in(*e);
            return p && xoj::kinds::offerOf(*p, *e) == Offer::YES;
        };
        // Also what the style bar leaves out: the width of whiteout
        const auto changeable = [e](xoj::kinds::PropertyLookup& lookup) {
            const auto* p = lookup.in(*e);
            return p && p->change != xoj::kinds::Change::NO;
        };
        canChangeColor = canChangeColor || offered(color) || offered(textColor);
        canChangeSize = canChangeSize || changeable(width);
        canChangeFill = canChangeFill || changeable(fill) || changeable(fillOpacity);
        canChangeLineStyle = canChangeLineStyle || offered(lineStyle);
        if (canChangeColor && canChangeSize && canChangeFill && canChangeLineStyle) {
            break;
        }
    }

    control->getToolHandler()->setSelectionEditTools(canChangeColor, canChangeSize, canChangeFill, canChangeLineStyle);
    notifyShapeStyleChanged(control);
}

void XournalView::repaintSelection(bool evenWithoutSelection) {
    EditSelection* selection = getSelection();
    if (!evenWithoutSelection && selection == nullptr) {
        return;
    }

    Range dirty;
    if (this->lastSelectionPaintBounds) {
        dirty = *this->lastSelectionPaintBounds;
    }
    if (selection) {
        const Range current = selection->getPaintBoundsInView();
        dirty = dirty.isValid() ? dirty.unite(current) : current;
        this->lastSelectionPaintBounds = current;
    } else {
        this->lastSelectionPaintBounds.reset();
    }

    if (dirty.isValid() && !dirty.empty()) {
        gtk_xournal_repaint_area(this->widget.get(), floor_cast<int>(dirty.minX), floor_cast<int>(dirty.minY),
                                 ceil_cast<int>(dirty.maxX), ceil_cast<int>(dirty.maxY));
    } else if (evenWithoutSelection) {
        gtk_xournal_repaint(this->widget.get());
    }
}

void XournalView::layoutPages() {
    this->lastSelectionPaintBounds.reset();
    this->getLayout()->recalculate();
    this->syncMediaAnimations();
}

auto XournalView::getDisplayHeight() const -> int { return gtk_widget_get_height(this->widget.get()); }

auto XournalView::getDisplayWidth() const -> int { return gtk_widget_get_width(this->widget.get()); }

auto XournalView::isPageVisible(size_t page, int* visibleHeight) const -> bool {
    if (auto rect = getVisibleRect(page)) {
        if (visibleHeight) {
            *visibleHeight = round_cast<int>(rect->height);
        }
        return true;
    }
    if (visibleHeight) {
        *visibleHeight = 0;
    }

    return false;
}

void XournalView::documentChanged(DocumentChangeType type) {
    if (type == DOCUMENT_CHANGE_PDF_UPDATED) {
        // Pages whose background looks different are announced on their own. A render job may be using the cache: keep
        // it.
        Document* doc = control->getDocument();
        std::shared_lock lock(*doc);
        if (this->cache) {
            this->cache->setDocument(doc->getPdfDocument());
        } else {
            setCache(std::make_shared<PdfCache>(doc->getPdfDocument(), control->getSettings()));
        }
        return;
    }

    if (type != DOCUMENT_CHANGE_CLEARED && type != DOCUMENT_CHANGE_COMPLETE) {
        return;
    }

    for (auto& view: this->viewPages) {
        retirePageView(*view);
    }
    // Sequences that hold no view (pressed beside the pages) must not carry on into the new ones either
    if (auto* input = GTK_XOURNAL(this->widget.get())->input) {
        input->cancelActiveToolInput();
    }

    XournalScheduler* scheduler = this->control->getScheduler();
    scheduler->lockRenderLane();
    scheduler->removeAllJobs();

    if (this->mediaAnimationController) {
        this->mediaAnimationController->clear();
    }

    clearSelection();

    recreatePdfCache();

    Document* doc = control->getDocument();
    doc->lock_shared();

    viewPages.clear();
    size_t pagecount = doc->getPageCount();
    viewPages.reserve(pagecount);
    for (size_t i = 0; i < pagecount; i++) {
        viewPages.emplace_back(std::make_unique<XojPageView>(this, doc->getPage(i)));
    }

    doc->unlock_shared();

    layoutPages();
    scrollTo(0);
    this->syncMediaAnimations();

    scheduler->unlockRenderLane();
}

auto XournalView::cut() -> bool {
    size_t p = getCurrentPage();
    if (p == npos || p >= viewPages.size()) {
        return false;
    }

    auto& page = viewPages[p];
    return page->cut();
}

auto XournalView::copy() -> bool {
    size_t p = getCurrentPage();
    if (p == npos || p >= viewPages.size()) {
        return false;
    }

    if (viewPages[p]->copy()) {
        return true;
    }

    auto* toolbox = control->getWindow()->getPdfToolbox();
    if (toolbox->hasSelection()) {
        toolbox->copyTextToClipboard();
        return true;
    }
    return false;
}

auto XournalView::paste() -> bool {
    size_t p = getCurrentPage();
    if (p == npos || p >= viewPages.size()) {
        return false;
    }

    auto& page = viewPages[p];
    return page->paste();
}

auto XournalView::actionDelete() -> bool {
    size_t p = getCurrentPage();
    if (p == npos || p >= viewPages.size()) {
        return false;
    }

    auto& page = viewPages[p];
    return page->actionDelete();
}

auto XournalView::getDocument() const -> Document* { return control->getDocument(); }

auto XournalView::getViewPages() const -> std::vector<std::unique_ptr<XojPageView>> const& { return viewPages; }

auto XournalView::getCursor() const -> XournalppCursor* { return control->getCursor(); }

auto XournalView::getSelection() const -> EditSelection* {
    g_return_val_if_fail(this->widget.get() != nullptr, nullptr);
    g_return_val_if_fail(GTK_IS_XOURNAL(this->widget.get()), nullptr);

    return GTK_XOURNAL(this->widget.get())->selection;
}

auto XournalView::getLayout() const -> Layout* { return gtk_xournal_get_layout(getWidget()); }

bool XournalView::isPreloadGenerationCurrent(std::uint64_t generation) const {
    return this->preloadGeneration.load(std::memory_order_acquire) == generation;
}
