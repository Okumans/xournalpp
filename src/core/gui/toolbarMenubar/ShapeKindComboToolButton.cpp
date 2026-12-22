#include "ShapeKindComboToolButton.h"

#include <cstddef>  // for size_t
#include <memory>   // for make_shared, make_unique
#include <utility>  // for move

#include <gio/gio.h>
#include <gtk/gtk.h>

#include "control/ToolHandler.h"
#include "control/actions/ActionDatabase.h"
#include "gui/IconNameHelper.h"
#include "gui/toolbarMenubar/ToolbarIcon.h"
#include "util/glib_casts.h"
#include "util/i18n.h"
#include "util/raii/GVariantSPtr.h"

using Entry = ShapeKindComboToolButton::Entry;
using Entries = ShapeKindComboToolButton::Entries;

static auto makeEntries(IconNameHelper& icons, const ActionDatabase& db) -> std::shared_ptr<Entries> {
    auto res = std::make_shared<Entries>();
    for (size_t i = 0; i < SHAPE_TOOL_KIND_COUNT; ++i) {
        const auto& spec = getShapeToolKindSpec(static_cast<ShapeToolKind>(i));
        Entry& e = (*res)[i];
        e.name = _(spec.label);
        e.icon = icons.iconName(spec.icon);
        e.gAction = db.getAction(spec.action);
        e.fullActionName = std::string("win.") + g_action_get_name(G_ACTION(e.gAction.get()));
    }
    return res;
}

/// Returns a floating ref
static GtkWidget* createPopoverEntry(const Entry& e) {
    GtkWidget* entry = gtk_toggle_button_new();
    gtk_actionable_set_action_name(GTK_ACTIONABLE(entry), e.fullActionName.c_str());
    GtkBox* box = GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6));
    gtk_button_set_child(GTK_BUTTON(entry), GTK_WIDGET(box));
    gtk_box_append(box, gtk_image_new_from_icon_name(e.icon.c_str()));
    gtk_box_append(box, gtk_label_new(e.name.c_str()));
    gtk_widget_set_tooltip_text(entry, e.name.c_str());
    return entry;
}

ShapeKindComboToolButton::ShapeKindComboToolButton(std::string id, IconNameHelper& icons, const ActionDatabase& db,
                                                   const ToolHandler& toolHandler):
        AbstractToolItem(std::move(id), Category::TOOLS),
        entries(makeEntries(icons, db)),
        toolHandler(toolHandler),
        iconName(icons.iconName("draw-rect")),
        description(_("Shape Combo")) {}

ShapeKindComboToolButton::~ShapeKindComboToolButton() = default;

/// Data structure for callbacks
struct ShapeComboData {
    GtkButton* button;
    GtkPopover* popover;
    std::shared_ptr<const Entries> entries;

    /// The prominent button follows the kind actions: whenever one gets checked, it becomes the button's kind
    void showKind(const Entry& e) {
        xoj::toolbar::setToolbarButtonIcon(button, e.icon.c_str());
        gtk_widget_set_tooltip_text(GTK_WIDGET(button), e.name.c_str());
        gtk_actionable_set_action_name(GTK_ACTIONABLE(button), e.fullActionName.c_str());
    }

    static void onKindStateChanged(GObject* action, GParamSpec*, ShapeComboData* self) {
        xoj::util::GVariantSPtr state(g_action_get_state(G_ACTION(action)), xoj::util::adopt);
        if (getGVariantValue<bool>(state.get())) {
            for (const Entry& e: *self->entries) {
                if (e.gAction.get() == G_SIMPLE_ACTION(action)) {
                    self->showKind(e);
                    break;
                }
            }
        }
        gtk_popover_popdown(self->popover);
    }
};

auto ShapeKindComboToolButton::createItem(bool horizontal) -> xoj::util::WidgetSPtr {
    auto data = std::make_unique<ShapeComboData>();
    data->entries = this->entries;

    {  // Create popover
        data->popover = GTK_POPOVER(gtk_popover_new());
        GtkBox* box = GTK_BOX(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0));
        gtk_popover_set_child(data->popover, GTK_WIDGET(box));
        gtk_widget_add_css_class(GTK_WIDGET(data->popover), "toolbar");

        for (const Entry& e: *this->entries) {
            gtk_box_append(box, createPopoverEntry(e));
        }
    }

    {  // Create prominent button
        GtkWidget* btn = gtk_toggle_button_new();
        data->button = GTK_BUTTON(btn);
        gtk_widget_set_focus_on_click(btn, false);  // keep keyboard focus on the canvas
        data->showKind((*entries)[static_cast<size_t>(toolHandler.getShapeKind())]);
    }

    // Create item
    GtkMenuButton* menubutton = GTK_MENU_BUTTON(gtk_menu_button_new());
    gtk_menu_button_set_popover(menubutton, GTK_WIDGET(data->popover));
    gtk_widget_set_focus_on_click(GTK_WIDGET(menubutton), false);
    gtk_menu_button_set_direction(menubutton, horizontal ? GTK_ARROW_DOWN : GTK_ARROW_RIGHT);

    GtkBox* box = GTK_BOX(gtk_box_new(horizontal ? GTK_ORIENTATION_HORIZONTAL : GTK_ORIENTATION_VERTICAL, 0));
    gtk_box_append(box, GTK_WIDGET(data->button));
    gtk_box_append(box, GTK_WIDGET(menubutton));

    auto item = xoj::util::WidgetSPtr(GTK_WIDGET(box), xoj::util::adopt);

    // Change the prominent icon when a kind gets selected (by any means)
    for (const Entry& e: *entries) {
        g_signal_connect(e.gAction.get(), "notify::state",
                         xoj::util::wrap_for_g_callback_v<ShapeComboData::onKindStateChanged>, data.get());
    }

    // Disconnect the signals and destroy *data if the widget is destroyed
    g_object_weak_ref(
            G_OBJECT(item.get()),
            +[](gpointer d, GObject*) {
                auto* data = static_cast<ShapeComboData*>(d);
                for (const Entry& e: *data->entries) {
                    g_signal_handlers_disconnect_by_data(e.gAction.get(), d);
                }
                delete data;
            },
            data.release());

    return item;
}

auto ShapeKindComboToolButton::getToolDisplayName() const -> std::string { return this->description; }

auto ShapeKindComboToolButton::getNewToolIcon() const -> GtkWidget* {
    return xoj::toolbar::newToolbarIcon(iconName.c_str());
}
