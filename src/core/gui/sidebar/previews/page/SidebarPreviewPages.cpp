#include "SidebarPreviewPages.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <numeric>
#include <utility>

#include "control/Control.h"
#include "control/ScrollHandler.h"
#include "control/pages/PageController.h"
#include "model/Document.h"
#include "model/XojPage.h"
#include "util/PlaceholderString.h"
#include "util/Util.h"
#include "util/i18n.h"
#include "util/safe_casts.h"

#include "SidebarPreviewPageEntry.h"

namespace {
constexpr SidebarPreviewBase::Menus MENUS{"PreviewPagesContextMenu", "btPagesMore", CommandMenu::PAGES};
constexpr auto TOOLBAR_ID = "PreviewPagesToolbar";

struct XoppPageDragPayload {
    std::vector<size_t> sortedIndices;
};

GType pageDragPayloadType() {
    static GType type = g_boxed_type_register_static(
            "XoppPageDragPayload",
            [](gpointer p) -> gpointer { return new XoppPageDragPayload(*static_cast<XoppPageDragPayload*>(p)); },
            [](gpointer p) { delete static_cast<XoppPageDragPayload*>(p); });
    return type;
}

constexpr double DRAG_ICON_SCALE = 0.6;
constexpr size_t MAX_COLUMNS = 7;
/// Large enough for its miniature to be wider than any page number
constexpr double PROBE_PAGE_SIZE = 600;

size_t bytesOf(const SidebarPreviewPicture& picture) {
    const auto miniature = picture.get();
    cairo_surface_t* surface = miniature.surface.get();
    return surface ? static_cast<size_t>(cairo_image_surface_get_stride(surface)) *
                             static_cast<size_t>(cairo_image_surface_get_height(surface)) :
                     0;
}
}  // namespace

SidebarPreviewPages::SidebarPreviewPages(Control* control): SidebarPreviewBase(control, MENUS, TOOLBAR_ID) {
    gtk_widget_add_css_class(this->mainBox.get(), "pages-sidebar");

    this->list = std::make_unique<xoj::widgets::LazyFlowBox>(static_cast<xoj::widgets::LazyFlowBox::Client&>(*this),
                                                             xoj::widgets::FlowLayout::Spec{MAX_COLUMNS, 6, 8});
    GtkWidget* flowBox = this->list->getWidget();
    gtk_widget_set_name(flowBox, "pagesFlowBox");
    gtk_widget_add_css_class(flowBox, "pages-flowbox");
    gtk_widget_set_valign(flowBox, GTK_ALIGN_START);
    gtk_widget_set_margin_top(flowBox, 8);
    gtk_widget_set_margin_bottom(flowBox, 10);
    gtk_widget_set_halign(flowBox, GTK_ALIGN_CENTER);

    this->reorder =
            std::make_unique<SidebarReorderDnd>(GTK_SCROLLED_WINDOW(this->scrollableBox.get()), flowBox,
                                                pageDragPayloadType(), static_cast<SidebarReorderDnd::Client&>(*this));
    this->list->followScroller(GTK_SCROLLED_WINDOW(this->scrollableBox.get()));
    makeProbes();  // GTK can measure the list before it has pages

    // A selection that is not on screen does not count: the page actions follow
    for (size_t i = 0; i < this->mappingSignalIds.size(); ++i) {
        this->mappingSignalIds[i] = g_signal_connect_swapped(
                this->scrollableBox.get(), i == 0 ? "map" : "unmap",
                G_CALLBACK(+[](SidebarPreviewPages* self) { self->onMappingChanged(); }), this);
    }

    // Multi-selection summary bar (slides up right above the bottom toolbar)
    this->selectionRevealer = gtk_revealer_new();
    gtk_revealer_set_transition_type(GTK_REVEALER(this->selectionRevealer), GTK_REVEALER_TRANSITION_TYPE_SLIDE_UP);
    gtk_revealer_set_reveal_child(GTK_REVEALER(this->selectionRevealer), FALSE);

    GtkWidget* revBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(revBox), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    GtkWidget* selBar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(selBar, "sidebar-selection-bar");
    this->selectionLabel = gtk_label_new("");
    gtk_widget_add_css_class(this->selectionLabel, "caption");
    gtk_widget_add_css_class(this->selectionLabel, "numeric");
    gtk_widget_set_hexpand(this->selectionLabel, TRUE);
    gtk_label_set_xalign(GTK_LABEL(this->selectionLabel), 0.0f);
    gtk_box_append(GTK_BOX(selBar), this->selectionLabel);

    GtkWidget* btClear = gtk_button_new_from_icon_name("window-close-symbolic");
    gtk_widget_add_css_class(btClear, "flat");
    gtk_widget_add_css_class(btClear, "circular");
    gtk_widget_set_tooltip_text(btClear, _("Clear selection (Esc)"));
    g_signal_connect_swapped(btClear, "clicked",
                             G_CALLBACK(+[](SidebarPreviewPages* self) { self->clearMultiSelection(); }), this);
    gtk_box_append(GTK_BOX(selBar), btClear);
    gtk_box_append(GTK_BOX(revBox), selBar);
    gtk_revealer_set_child(GTK_REVEALER(this->selectionRevealer), revBox);
    gtk_box_insert_child_after(GTK_BOX(this->mainBox.get()), this->selectionRevealer, this->scrollableBox.get());

    // Keyboard shortcuts on pagesFlowBox
    GtkEventController* keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed",
                     G_CALLBACK(+[](GtkEventControllerKey*, guint keyval, guint, GdkModifierType state,
                                    gpointer data) -> gboolean {
                         auto* self = static_cast<SidebarPreviewPages*>(data);
                         const GdkModifierType mods =
                                 static_cast<GdkModifierType>(state & gtk_accelerator_get_default_mod_mask());
                         if (mods == GDK_CONTROL_MASK && (keyval == GDK_KEY_a || keyval == GDK_KEY_A)) {
                             self->selectAllPages();
                             return TRUE;
                         }
                         if (mods == GDK_ALT_MASK && keyval == GDK_KEY_Up) {
                             auto& pages = self->control->getPageController();
                             pages.movePagesTowardsBeginning(pages.selectedPages());
                             return TRUE;
                         }
                         if (mods == GDK_ALT_MASK && keyval == GDK_KEY_Down) {
                             auto& pages = self->control->getPageController();
                             pages.movePagesTowardsEnd(pages.selectedPages());
                             return TRUE;
                         }
                         if (mods == 0 && (keyval == GDK_KEY_Delete || keyval == GDK_KEY_BackSpace)) {
                             auto& pages = self->control->getPageController();
                             pages.deletePages(pages.selectedPages());
                             return TRUE;
                         }
                         if (mods == 0 && keyval == GDK_KEY_Escape) {
                             if (!self->multiSelectedIndices.empty()) {
                                 self->clearMultiSelection();
                                 return TRUE;
                             }
                             return FALSE;
                         }
                         return FALSE;
                     }),
                     this);
    gtk_widget_add_controller(flowBox, keys);
}

SidebarPreviewPages::~SidebarPreviewPages() {
    for (gulong id: this->mappingSignalIds) {
        g_signal_handler_disconnect(this->scrollableBox.get(), id);
    }
    this->list.reset();  // Before the cards
}

size_t SidebarPreviewPages::getEntryCount() const { return this->pages.size(); }

void SidebarPreviewPages::forEachEntry(const std::function<void(SidebarPreviewBaseEntry&)>& visit) {
    for (auto& page: this->pages) {
        if (page.card) {
            visit(*page.card);
        }
    }
}

std::optional<graphene_rect_t> SidebarPreviewPages::getEntryBounds(size_t index) {
    const auto place = this->list->getPlace(index);
    if (!place) {
        return std::nullopt;
    }
    graphene_point_t origin{};
    const graphene_point_t zero{};
    if (!gtk_widget_compute_point(this->list->getWidget(), getScrolledContent(), &zero, &origin)) {
        return std::nullopt;
    }
    return GRAPHENE_RECT_INIT(origin.x + static_cast<float>(place->x), origin.y + static_cast<float>(place->y),
                              static_cast<float>(place->width), static_cast<float>(place->height));
}

bool SidebarPreviewPages::areEntryBoundsFinal() const { return this->list->isLaidOut(); }

void SidebarPreviewPages::listLaidOut() {
    layout();  // Scrolls, if the list was to be scrolled before the places in it were known
}

std::optional<size_t> SidebarPreviewPages::getItemToEnter() const {
    return this->selectedEntry < this->pages.size() ? std::make_optional(this->selectedEntry) : std::nullopt;
}

void SidebarPreviewPages::makeProbes() {
    const auto addProbe = [this](double pageSize, size_t index) {
        const auto page = std::make_shared<XojPage>(pageSize, pageSize);
        this->list->addProbe(
                this->probes.emplace_back(std::make_unique<SidebarPreviewPageEntry>(this, page, index))->getWidget());
    };
    if (this->probes.empty()) {
        addProbe(PROBE_PAGE_SIZE, 0);
    }
    while (this->probes.size() < 1 + std::to_string(this->pages.size()).size()) {
        addProbe(1, std::stoul(std::string(this->probes.size(), '8')) - 1);
    }
}

bool SidebarPreviewPages::measureItemFrame() {
    const auto sizeOf = [](const std::unique_ptr<SidebarPreviewPageEntry>& probe) {
        GtkRequisition size;
        gtk_widget_get_preferred_size(probe->getWidget(), &size, nullptr);
        return size;
    };
    const auto& large = this->probes.front();
    const GtkRequisition size = sizeOf(large);
    CardFrame now{size.width - large->getWidth(), size.height - large->getHeight(), {}};
    for (size_t digits = 1; digits < this->probes.size(); ++digits) {
        now.minimumWidths.push_back(sizeOf(this->probes[digits]).width);
    }
    const bool changed = now != this->cardFrame;
    this->cardFrame = std::move(now);
    return changed;
}

xoj::widgets::FlowLayout::Size SidebarPreviewPages::getItemSize(size_t index) const {
    const auto miniature = SidebarPreviewPageEntry::miniatureSize(*this->pages[index].page, getZoom());
    const size_t digits = std::to_string(index + 1).size();
    return {std::max(this->cardFrame.minimumWidths[digits - 1], miniature.width + this->cardFrame.width),
            miniature.height + this->cardFrame.height};
}

GtkWidget* SidebarPreviewPages::makeItem(size_t index) {
    Page& page = this->pages[index];
    page.card = std::make_unique<SidebarPreviewPageEntry>(this, page.page, index);
    if (page.kept) {
        page.card->takePicture(page.kept);
        page.kept.reset();
    }
    attachCardControllers(page.card.get());
    syncCard(index);
    return page.card->getWidget();
}

void SidebarPreviewPages::dropItem(size_t index) {
    Page& page = this->pages[index];
    page.kept = page.card->getPicture();
    page.kept->removePlaceholder();
    page.keptSince = ++this->keptCount;
    page.card.reset();
    limitKeptMiniatures();
}

size_t SidebarPreviewPages::getKeptBytes() const {
    return std::accumulate(this->pages.begin(), this->pages.end(), size_t{0},
                           [](size_t sum, const Page& page) { return sum + (page.kept ? bytesOf(*page.kept) : 0); });
}

void SidebarPreviewPages::limitKeptMiniatures() {
    size_t total = getKeptBytes();
    if (total <= MAX_KEPT_BYTES) {
        return;
    }
    std::vector<Page*> keeping;
    for (Page& page: this->pages) {
        if (page.kept) {
            keeping.push_back(&page);
        }
    }
    std::sort(keeping.begin(), keeping.end(), [](Page* a, Page* b) { return a->keptSince < b->keptSince; });
    for (Page* page: keeping) {
        total -= std::min(total, bytesOf(*page->kept));
        page->kept.reset();
        if (total <= MAX_KEPT_BYTES * 3 / 4) {
            break;
        }
    }
}

void SidebarPreviewPages::lookChanged() {
    const auto update = [](SidebarPreviewPageEntry& card) { card.updateNumberingStyle(); };
    for (auto& page: this->pages) {
        if (page.card) {
            update(*page.card);
        } else if (page.kept) {
            page.kept->contentChanged();
        }
    }
    for (const auto& probe: this->probes) {
        update(*probe);
    }
    SidebarPreviewBase::lookChanged();
}

void SidebarPreviewPages::syncCard(size_t index) {
    if (auto& card = this->pages[index].card) {
        if (card->getIndex() != index) {
            card->setIndex(index);
        }
        card->setCurrent(index == this->selectedEntry);
        card->setMultiSelected(this->multiSelectedIndices.count(index) != 0);
        card->setDragging(
                std::binary_search(this->activeDraggedIndices.begin(), this->activeDraggedIndices.end(), index));
    }
}

void SidebarPreviewPages::onMappingChanged() {
    // Not while the whole window goes away
    GtkRoot* root = gtk_widget_get_root(this->scrollableBox.get());
    if (root && gtk_widget_get_mapped(GTK_WIDGET(root))) {
        this->control->getPageController().updatePageActions();
    }
}

void SidebarPreviewPages::enableSidebar() {
    SidebarPreviewBase::enableSidebar();
    if (this->pages.empty()) {
        updatePreviews();
    }
    pageSelected(this->selectedEntry);
    // The list is mapped before the tab counts as shown
    onMappingChanged();
}

std::vector<size_t> SidebarPreviewPages::getSelectedPages() const {
    if (this->isDisplayed()) {
        return {this->multiSelectedIndices.begin(), this->multiSelectedIndices.end()};
    }
    return {};
}

void SidebarPreviewPages::setSelection(std::set<size_t> pages) {
    if (pages.size() < 2) {
        pages.clear();
    }
    this->multiSelectedIndices = std::move(pages);
    syncSelectionVisuals();
}

void SidebarPreviewPages::attachCardControllers(SidebarPreviewPageEntry* entry) {
    GtkWidget* item = entry->getWidget();

    // Primary click (Click / Ctrl+Click / Shift+Click)
    GtkGesture* leftClick = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(leftClick), GDK_BUTTON_PRIMARY);
    g_signal_connect(leftClick, "released", G_CALLBACK(+[](GtkGestureClick* g, gint, gdouble, gdouble, gpointer data) {
                         auto* entry = static_cast<SidebarPreviewPageEntry*>(data);
                         const GdkModifierType mods =
                                 gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(g));
                         const bool ctrl = (mods & GDK_CONTROL_MASK) != 0;
                         const bool shift = (mods & GDK_SHIFT_MASK) != 0;
                         entry->sidebar->onCardActivated(entry->getIndex(), ctrl, shift);
                         gtk_widget_grab_focus(entry->getWidget());
                     }),
                     entry);
    gtk_widget_add_controller(item, GTK_EVENT_CONTROLLER(leftClick));

    // Secondary click (preserve multi-selection if right-clicking inside it)
    GtkGesture* rightClick = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(rightClick), GDK_BUTTON_SECONDARY);
    g_signal_connect(rightClick, "pressed",
                     G_CALLBACK(+[](GtkGestureClick* g, gint, gdouble x, gdouble y, gpointer data) {
                         auto* entry = static_cast<SidebarPreviewPageEntry*>(data);
                         auto* self = entry->sidebar;
                         const size_t idx = entry->getIndex();
                         if (self->multiSelectedIndices.count(idx) == 0) {
                             self->onCardActivated(idx, false, false);
                         }
                         self->openPreviewContextMenu(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g)), x, y);
                     }),
                     entry);
    gtk_widget_add_controller(item, GTK_EVENT_CONTROLLER(rightClick));

    // Keyboard activation on focused card
    GtkEventController* cardKeys = gtk_event_controller_key_new();
    g_signal_connect(cardKeys, "key-pressed",
                     G_CALLBACK(+[](GtkEventControllerKey*, guint keyval, guint, GdkModifierType state,
                                    gpointer data) -> gboolean {
                         auto* entry = static_cast<SidebarPreviewPageEntry*>(data);
                         auto* self = entry->sidebar;
                         const GdkModifierType mods =
                                 static_cast<GdkModifierType>(state & gtk_accelerator_get_default_mod_mask());
                         if ((mods & ~(GDK_CONTROL_MASK | GDK_SHIFT_MASK)) == 0 &&
                             (keyval == GDK_KEY_space || keyval == GDK_KEY_KP_Space)) {
                             self->onCardActivated(entry->getIndex(), (mods & GDK_CONTROL_MASK) != 0,
                                                   (mods & GDK_SHIFT_MASK) != 0);
                             return TRUE;
                         }
                         if (mods == 0 && (keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter)) {
                             self->onCardActivated(entry->getIndex(), false, false);
                             self->control->firePageSelected(entry->getIndex());
                             return TRUE;
                         }
                         if (keyval == GDK_KEY_Menu || (mods == GDK_SHIFT_MASK && keyval == GDK_KEY_F10)) {
                             self->openPreviewContextMenu(entry->getWidget(), 12.0, 12.0);
                             return TRUE;
                         }
                         return FALSE;
                     }),
                     entry);
    gtk_widget_add_controller(item, cardKeys);
}

GdkContentProvider* SidebarPreviewPages::prepareDrag(GtkWidget* item) {
    const auto index = this->list->indexOf(item);
    if (!index) {
        return nullptr;
    }
    const size_t idx = *index;
    // A card outside the selection is dragged alone
    if (this->multiSelectedIndices.count(idx) == 0) {
        this->activeDraggedIndices = {idx};
    } else {
        this->activeDraggedIndices.assign(this->multiSelectedIndices.begin(), this->multiSelectedIndices.end());
    }
    XoppPageDragPayload payload;
    payload.sortedIndices = this->activeDraggedIndices;
    return gdk_content_provider_new_typed(pageDragPayloadType(), &payload);
}

void SidebarPreviewPages::dragStarted(GtkWidget*) {
    for (size_t idx: this->activeDraggedIndices) {
        syncCard(idx);
    }
}

GtkWidget* SidebarPreviewPages::createDragIcon(GtkWidget* item) const {
    const size_t count = this->activeDraggedIndices.size();
    GtkWidget* icon = gtk_overlay_new();
    gtk_widget_add_css_class(icon, "page-drag-icon");
    gtk_overlay_set_child(GTK_OVERLAY(icon),
                          this->pages[*this->list->indexOf(item)].card->createThumbnailCopy(DRAG_ICON_SCALE));
    if (count > 1) {
        gtk_widget_add_css_class(icon, "is-stack");
        GtkWidget* badge = gtk_label_new(std::to_string(count).c_str());
        for (const char* cssClass: {"drag-count-badge", "numeric"}) {
            gtk_widget_add_css_class(badge, cssClass);
        }
        gtk_widget_set_halign(badge, GTK_ALIGN_END);
        gtk_widget_set_valign(badge, GTK_ALIGN_END);
        gtk_overlay_add_overlay(GTK_OVERLAY(icon), badge);
    }
    return icon;
}

void SidebarPreviewPages::dragEnded() {
    this->activeDraggedIndices.clear();
    // All of them: the dragged ones may have moved
    for (size_t i = 0; i < this->pages.size(); ++i) {
        syncCard(i);
    }
}

std::optional<SidebarReorderDnd::Line> SidebarPreviewPages::getDropLine(const GValue* value, double x, double y) const {
    const auto* payload = value ? static_cast<const XoppPageDragPayload*>(g_value_get_boxed(value)) : nullptr;
    const std::vector<size_t>& dragged = payload ? payload->sortedIndices : this->activeDraggedIndices;
    const auto [insertBefore, line] = findDropPosition(x, y);
    if (dragged.empty() || isNoOpDrop(dragged, insertBefore)) {
        return std::nullopt;
    }
    return line;
}

bool SidebarPreviewPages::drop(const GValue* value, double x, double y) {
    const auto* payload = static_cast<const XoppPageDragPayload*>(g_value_get_boxed(value));
    if (!payload || payload->sortedIndices.empty()) {
        return false;
    }
    const size_t insertBefore = findDropPosition(x, y).first;
    if (isNoOpDrop(payload->sortedIndices, insertBefore)) {
        return false;
    }
    this->control->getPageController().movePages(payload->sortedIndices, insertBefore);
    return true;
}

void SidebarPreviewPages::updatePreviews() {
    this->reorder->cancelDrag();
    this->list->reset(0);
    this->pages.clear();
    this->multiSelectedIndices.clear();
    this->activeDraggedIndices.clear();
    this->anchorIndex.reset();

    Document* doc = this->getControl()->getDocument();
    doc->lock_shared();
    size_t len = doc->getPageCount();
    this->pages.resize(len);
    for (size_t i = 0; i < len; i++) {
        this->pages[i].page = doc->getPage(i);
    }
    doc->unlock_shared();
    makeProbes();
    this->list->reset(len);

    syncSelectionVisuals();
    layout();
}

void SidebarPreviewPages::pageSizeChanged(size_t page) {
    if (page == npos || page >= this->pages.size()) {
        return;
    }
    Page& p = this->pages[page];
    p.kept.reset();
    if (p.card) {
        p.card->updateSize();
        p.card->repaint();
    }
    this->list->resize();
    layout();
}

void SidebarPreviewPages::pageChanged(size_t page) {
    if (page == npos || page >= this->pages.size()) {
        return;
    }
    Page& p = this->pages[page];
    if (p.card) {
        p.card->repaint();
    } else if (p.kept) {
        p.kept->contentChanged();
    }
}

void SidebarPreviewPages::pageDeleted(size_t page) {
    if (page >= this->pages.size()) {
        return;
    }

    this->reorder->cancelDrag();
    this->list->remove(page);
    this->pages.erase(this->pages.begin() + as_signed(page));

    renumberPages([page](size_t idx) -> std::optional<size_t> {
        if (idx == page) {
            return std::nullopt;
        }
        return idx > page ? idx - 1 : idx;
    });
    layout();
}

void SidebarPreviewPages::pageInserted(size_t number, const PageRef& page) {
    this->reorder->cancelDrag();
    Page inserted;
    inserted.page = page;
    this->pages.insert(this->pages.begin() + as_signed(number), std::move(inserted));
    makeProbes();
    this->list->insert(number);

    renumberPages([number](size_t idx) { return idx >= number ? idx + 1 : idx; });
    layout();
}

void SidebarPreviewPages::pageMoved(size_t oldPos, size_t newPos) {
    if (oldPos == newPos || oldPos >= this->pages.size() || newPos >= this->pages.size()) {
        return;
    }

    this->reorder->cancelDrag();
    const auto at = [this](size_t i) { return this->pages.begin() + as_signed(i); };
    if (oldPos < newPos) {
        std::rotate(at(oldPos), at(oldPos) + 1, at(newPos) + 1);
    } else {
        std::rotate(at(newPos), at(oldPos), at(oldPos) + 1);
    }
    this->list->move(oldPos, newPos);

    renumberPages([oldPos, newPos](size_t idx) { return pageNumberAfterMove(idx, oldPos, newPos); });
    layout();
}

void SidebarPreviewPages::renumberPages(const std::function<std::optional<size_t>(size_t)>& renumber) {
    if (this->selectedEntry != npos) {
        this->selectedEntry = renumber(this->selectedEntry).value_or(npos);
    }
    if (this->anchorIndex) {
        this->anchorIndex = renumber(*this->anchorIndex);
    }
    const auto renumbered = [&renumber](const auto& indices) {
        std::set<size_t> result;
        for (size_t idx: indices) {
            if (auto moved = renumber(idx)) {
                result.insert(*moved);
            }
        }
        return result;
    };
    const auto dragged = renumbered(this->activeDraggedIndices);
    this->activeDraggedIndices.assign(dragged.begin(), dragged.end());
    setSelection(renumbered(this->multiSelectedIndices));
}

void SidebarPreviewPages::pageSelected(size_t page) {
    const bool changed = page != this->selectedEntry;
    this->selectedEntry = page;
    // Going to a page outside the selection drops it
    if (changed && !this->multiSelectedIndices.empty() && this->multiSelectedIndices.count(page) == 0) {
        this->anchorIndex = page;
        setSelection({});
        this->control->getPageController().updatePageActions();
    }
    if (!this->enabled) {
        return;
    }
    syncSelectionVisuals();
    if (this->selectedEntry != npos && this->selectedEntry < this->pages.size()) {
        requestScrollToPreview();
    }
}

void SidebarPreviewPages::onCardActivated(size_t index, bool ctrlHeld, bool shiftHeld) {
    if (index >= this->pages.size()) {
        return;
    }

    std::set<size_t> picked;
    const size_t rangeStart = this->anchorIndex.value_or(this->selectedEntry);
    if (shiftHeld && rangeStart < this->pages.size()) {
        const size_t a = std::min(rangeStart, index);
        const size_t b = std::max(rangeStart, index);
        if (ctrlHeld) {
            picked = this->multiSelectedIndices;
        }
        for (size_t i = a; i <= b; ++i) {
            picked.insert(i);
        }
    } else if (ctrlHeld) {
        picked = this->multiSelectedIndices;
        if (picked.empty() && this->selectedEntry != npos && this->selectedEntry < this->pages.size()) {
            picked.insert(this->selectedEntry);
        }
        if (picked.count(index) == 0) {
            picked.insert(index);
        } else if (picked.size() > 1) {
            picked.erase(index);
        }
        this->anchorIndex = index;
    } else {
        picked = {index};
        this->anchorIndex = index;
    }

    // One page picked alone is gone to: the current page is the selection then
    if (picked.size() == 1) {
        const PageRef page = this->pages[*picked.begin()].page;
        if (this->control->getCurrentPageNo() != *picked.begin()) {
            this->control->getScrollHandler()->jumpToPage(page);
        }
        this->control->firePageSelected(page);
    }

    setSelection(std::move(picked));
    this->control->getPageController().updatePageActions();
}

void SidebarPreviewPages::clearMultiSelection() {
    setSelection({});
    this->control->getPageController().updatePageActions();
}

void SidebarPreviewPages::selectAllPages() {
    std::set<size_t> all;
    for (size_t i = 0; i < this->pages.size(); ++i) {
        all.insert(i);
    }
    setSelection(std::move(all));
    this->control->getPageController().updatePageActions();
}

void SidebarPreviewPages::syncSelectionVisuals() {
    const bool showMulti = !this->multiSelectedIndices.empty();
    for (size_t i = 0; i < this->pages.size(); ++i) {
        syncCard(i);
    }
    if (showMulti) {
        const std::string text = FS(_F("{1} selected") % this->multiSelectedIndices.size());
        gtk_label_set_text(GTK_LABEL(this->selectionLabel), text.c_str());
    }
    gtk_revealer_set_reveal_child(GTK_REVEALER(this->selectionRevealer), showMulti);
}

bool SidebarPreviewPages::isNoOpDrop(const std::vector<size_t>& dragged, size_t insertBefore) const {
    if (this->pages.size() <= 1 || dragged.empty() || insertBefore > this->pages.size()) {
        return true;
    }
    size_t leftCount = 0;
    for (size_t idx: dragged) {
        if (idx < insertBefore) {
            ++leftCount;
        }
    }
    const size_t destStart = insertBefore - leftCount;
    for (size_t i = 0; i < dragged.size(); ++i) {
        if (dragged[i] != destStart + i) {
            return false;
        }
    }
    return true;
}

std::pair<size_t, SidebarReorderDnd::Line> SidebarPreviewPages::findDropPosition(double x, double y) const {
    std::vector<graphene_rect_t> cards;
    cards.reserve(this->pages.size());
    const auto origin = this->reorder->getBounds(this->list->getWidget()).value_or(graphene_rect_t{}).origin;
    for (const GdkRectangle& place: this->list->getPlaces()) {
        cards.push_back(GRAPHENE_RECT_INIT(origin.x + static_cast<float>(place.x),
                                           origin.y + static_cast<float>(place.y), static_cast<float>(place.width),
                                           static_cast<float>(place.height)));
    }
    return SidebarReorderDnd::findGridPosition(cards, x, y);
}
