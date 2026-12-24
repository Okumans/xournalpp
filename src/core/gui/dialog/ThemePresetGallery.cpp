#include "ThemePresetGallery.h"

#include <memory>   // for shared_ptr
#include <utility>  // for move

#include "util/raii/GObjectSPtr.h"

namespace {
/// The width is the smallest one: the cards of a line share the width of the window
constexpr int CARD_WIDTH = 132;
constexpr int CARD_HEIGHT = 104;
/// Longer names are cut off rather than leaving room for fewer cards in a line
constexpr int NAME_CHARS = 14;
/// In the list of a combo row, and in the row itself
constexpr int LIST_WIDTH = 108;
constexpr int LIST_HEIGHT = 72;
constexpr int ROW_WIDTH = 72;
constexpr int ROW_HEIGHT = 48;
constexpr int CHECK_SIZE = 16;

/// The drawing area is the only child of the returned frame
GtkWidget* newPreviewFrame(int width, int height) {
    // The name next to the picture says it all to a screen reader
    GtkWidget* area = GTK_WIDGET(
            g_object_new(GTK_TYPE_DRAWING_AREA, "accessible-role", GTK_ACCESSIBLE_ROLE_PRESENTATION, nullptr));
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(area), width);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(area), height);
    gtk_widget_set_hexpand(area, true);

    GtkWidget* frame = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(frame, "theme-preview");
    gtk_widget_set_overflow(frame, GTK_OVERFLOW_HIDDEN);
    gtk_box_append(GTK_BOX(frame), area);
    return frame;
}

GtkWidget* newCheckMark() {
    GtkWidget* mark = GTK_WIDGET(g_object_new(GTK_TYPE_IMAGE, "icon-name", "object-select-symbolic", "accessible-role",
                                              GTK_ACCESSIBLE_ROLE_PRESENTATION, nullptr));
    gtk_image_set_pixel_size(GTK_IMAGE(mark), CHECK_SIZE);
    gtk_widget_add_css_class(mark, "theme-preview-check");
    return mark;
}

GtkWidget* newNameLabel() {
    GtkWidget* label = gtk_label_new(nullptr);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    return label;
}
}  // namespace

ThemePresetGallery::ThemePresetGallery(GtkFlowBox* flowBox, std::function<void()> chosen):
        flowBox(flowBox, xoj::util::ref), chosen(std::move(chosen)) {
    // GTK also emits this when the cards get the focus and the same card stays selected. That is no change, and nobody
    // else may take it for one: this handler comes first, as it connects before the gallery is handed out.
    g_signal_connect_swapped(flowBox, "selected-children-changed", G_CALLBACK(+[](ThemePresetGallery* self) {
                                 const size_t now = self->getSelected();
                                 if (now == self->lastSelected) {
                                     g_signal_stop_emission_by_name(self->flowBox.get(), "selected-children-changed");
                                     return;
                                 }
                                 self->lastSelected = now;
                                 if (!self->updating) {
                                     self->chosen();
                                 }
                             }),
                             this);
    // Choosing a card overwrites the colors: walking over the cards must not do so. The arrows only move the focus,
    // Enter and Space choose.
    g_signal_connect(flowBox, "move-cursor",
                     G_CALLBACK(+[](GtkFlowBox* box, GtkMovementStep step, gint count, gboolean extend, gboolean modify,
                                    gpointer) -> gboolean {
                         if (modify) {
                             return false;
                         }
                         g_signal_stop_emission_by_name(box, "move-cursor");
                         gboolean handled = false;
                         g_signal_emit_by_name(box, "move-cursor", step, count, extend, true, &handled);
                         return handled;
                     }),
                     nullptr);
    // Tab leaves the cards, however many there are: from the last one (or the first one) it goes on by itself
    GtkEventController* keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed",
                     G_CALLBACK(+[](GtkEventControllerKey* c, guint key, guint, GdkModifierType, gpointer) -> gboolean {
                         GtkWidget* box = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(c));
                         GtkWidget* end = key == GDK_KEY_Tab          ? gtk_widget_get_last_child(box) :
                                          key == GDK_KEY_ISO_Left_Tab ? gtk_widget_get_first_child(box) :
                                                                        nullptr;
                         if (end) {
                             gtk_widget_grab_focus(end);
                         }
                         return false;
                     }),
                     nullptr);
    gtk_widget_add_controller(GTK_WIDGET(flowBox), keys);
}

ThemePresetGallery::~ThemePresetGallery() { g_signal_handlers_disconnect_by_data(this->flowBox.get(), this); }

GtkWidget* ThemePresetGallery::createCard(const std::string& name) {
    GtkWidget* frame = newPreviewFrame(CARD_WIDTH, CARD_HEIGHT);
    auto* area = GTK_DRAWING_AREA(gtk_widget_get_first_child(frame));
    this->previews.push_back(area);

    GtkWidget* label = newNameLabel();
    gtk_label_set_text(GTK_LABEL(label), name.c_str());
    gtk_label_set_max_width_chars(GTK_LABEL(label), NAME_CHARS);

    GtkWidget* caption = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_widget_set_halign(caption, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(caption), newCheckMark());
    gtk_box_append(GTK_BOX(caption), label);
    // As wide as the mark on the other side: the name is in the middle of the card, with and without the mark
    GtkWidget* balance = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_size_request(balance, CHECK_SIZE, -1);
    gtk_box_append(GTK_BOX(caption), balance);

    GtkWidget* card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_box_append(GTK_BOX(card), frame);
    gtk_box_append(GTK_BOX(card), caption);

    GtkWidget* child = gtk_flow_box_child_new();
    gtk_flow_box_child_set_child(GTK_FLOW_BOX_CHILD(child), card);
    gtk_widget_set_tooltip_text(child, name.c_str());  // the label may be cut off
    gtk_accessible_update_property(GTK_ACCESSIBLE(child), GTK_ACCESSIBLE_PROPERTY_LABEL, name.c_str(), -1);
    return child;
}

void ThemePresetGallery::setCards(const std::vector<std::string>& names, size_t selected) {
    this->updating = true;
    while (GtkFlowBoxChild* child = gtk_flow_box_get_child_at_index(this->flowBox.get(), 0)) {
        gtk_flow_box_remove(this->flowBox.get(), GTK_WIDGET(child));
    }
    this->previews.clear();
    for (const auto& name: names) {
        gtk_flow_box_append(this->flowBox.get(), createCard(name));
    }
    this->updating = false;
    select(selected);
}

void ThemePresetGallery::setPreview(size_t index, const xoj::theme::ThemePreview& preview) {
    preview.showIn(this->previews.at(index));
}

void ThemePresetGallery::select(size_t index) {
    this->updating = true;
    if (GtkFlowBoxChild* child = gtk_flow_box_get_child_at_index(this->flowBox.get(), static_cast<int>(index))) {
        gtk_flow_box_select_child(this->flowBox.get(), child);
    }
    this->updating = false;
}

size_t ThemePresetGallery::getSelected() const {
    size_t index = 0;
    gtk_flow_box_selected_foreach(
            this->flowBox.get(),
            +[](GtkFlowBox*, GtkFlowBoxChild* child, gpointer d) {
                *static_cast<size_t*>(d) = static_cast<size_t>(gtk_flow_box_child_get_index(child));
            },
            &index);
    return index;
}

namespace {
struct ComboPreviews {
    AdwComboRow* row;  ///< Owns the factory, which owns this
    std::shared_ptr<const std::vector<xoj::theme::ThemePreview>> previews;
    int width;
    int height;
    bool markSelected;
};

constexpr const char* AREA_KEY = "themePreviewArea";
constexpr const char* NAME_KEY = "themePreviewName";
constexpr const char* CHECK_KEY = "themePreviewCheck";

template <class Widget>
Widget* part(GtkListItem* item, const char* key) {
    return static_cast<Widget*>(g_object_get_data(G_OBJECT(item), key));
}

/// The list shows the model of the row, but the row itself a model with just the selected item
guint positionInModel(GtkListItem* item, AdwComboRow* row) {
    GListModel* model = adw_combo_row_get_model(row);
    const guint count = g_list_model_get_n_items(model);
    for (guint i = 0; i < count; ++i) {
        xoj::util::GObjectSPtr<GObject> object(G_OBJECT(g_list_model_get_item(model, i)), xoj::util::adopt);
        if (object.get() == gtk_list_item_get_item(item)) {
            return i;
        }
    }
    return GTK_INVALID_LIST_POSITION;
}

void updateCheckMark(GtkListItem* item, AdwComboRow* row) {
    gtk_widget_set_opacity(part<GtkWidget>(item, CHECK_KEY),
                           positionInModel(item, row) == adw_combo_row_get_selected(row) ? 1 : 0);
}

void onSelectedChanged(AdwComboRow* row, GParamSpec*, GtkListItem* item) { updateCheckMark(item, row); }

void setupItem(GtkListItemFactory*, GtkListItem* item, ComboPreviews* previews) {
    GtkWidget* frame = newPreviewFrame(previews->width, previews->height);
    gtk_widget_set_valign(frame, GTK_ALIGN_CENTER);
    gtk_widget_set_hexpand(frame, false);
    GtkWidget* name = newNameLabel();
    gtk_label_set_xalign(GTK_LABEL(name), 0);

    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_append(GTK_BOX(box), frame);
    gtk_box_append(GTK_BOX(box), name);
    if (previews->markSelected) {
        gtk_widget_set_hexpand(name, true);
        GtkWidget* check = newCheckMark();
        gtk_box_append(GTK_BOX(box), check);
        g_object_set_data(G_OBJECT(item), CHECK_KEY, check);
    }
    gtk_list_item_set_child(item, box);
    g_object_set_data(G_OBJECT(item), AREA_KEY, gtk_widget_get_first_child(frame));
    g_object_set_data(G_OBJECT(item), NAME_KEY, name);
}

void bindItem(GtkListItemFactory*, GtkListItem* item, ComboPreviews* previews) {
    gtk_label_set_text(part<GtkLabel>(item, NAME_KEY),
                       gtk_string_object_get_string(GTK_STRING_OBJECT(gtk_list_item_get_item(item))));
    // The model may be changing: then the new previews are yet to come
    if (const guint position = positionInModel(item, previews->row); position < previews->previews->size()) {
        previews->previews->at(position).showIn(part<GtkDrawingArea>(item, AREA_KEY));
    }
    if (previews->markSelected) {
        updateCheckMark(item, previews->row);
        g_signal_connect(previews->row, "notify::selected", G_CALLBACK(onSelectedChanged), item);
    }
}

void unbindItem(GtkListItemFactory*, GtkListItem* item, ComboPreviews* previews) {
    g_signal_handlers_disconnect_by_data(previews->row, item);
}

xoj::util::GObjectSPtr<GtkListItemFactory> newPreviewFactory(ComboPreviews data) {
    xoj::util::GObjectSPtr<GtkListItemFactory> factory(gtk_signal_list_item_factory_new(), xoj::util::adopt);
    auto* previews = new ComboPreviews(std::move(data));
    g_object_set_data_full(
            G_OBJECT(factory.get()), "themePreviews", previews,
            +[](gpointer d) { delete static_cast<ComboPreviews*>(d); });
    g_signal_connect(factory.get(), "setup", G_CALLBACK(setupItem), previews);
    g_signal_connect(factory.get(), "bind", G_CALLBACK(bindItem), previews);
    g_signal_connect(factory.get(), "unbind", G_CALLBACK(unbindItem), previews);
    return factory;
}
}  // namespace

void showThemePreviews(AdwComboRow* row, std::vector<xoj::theme::ThemePreview> previews) {
    auto shared = std::make_shared<const std::vector<xoj::theme::ThemePreview>>(std::move(previews));
    adw_combo_row_set_factory(row, newPreviewFactory({row, shared, ROW_WIDTH, ROW_HEIGHT, false}).get());
    adw_combo_row_set_list_factory(row, newPreviewFactory({row, shared, LIST_WIDTH, LIST_HEIGHT, true}).get());
}
