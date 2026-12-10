#include "ToolbarManageDialog.h"

#include <string>  // for allocator, string
#include <vector>  // for vector

#include <glib-object.h>  // for g_signal_connect, G_DECLARE_FINAL_TYPE

#include "gui/Builder.h"
#include "gui/toolbarMenubar/model/ToolbarData.h"   // for ToolbarData
#include "gui/toolbarMenubar/model/ToolbarModel.h"  // for ToolbarModel
#include "util/Assert.h"                            // for xoj_assert
#include "util/i18n.h"                              // for _
#include "util/raii/CStringWrapper.h"

class GladeSearchpath;

constexpr auto UI_FILE = "toolbarManageDialog.ui";
constexpr auto UI_DIALOG_NAME = "manageToolbarsDialog";

namespace {

#define XOJ_TYPE_TOOLBAR_LIST_ITEM (xoj_toolbar_list_item_get_type())
G_DECLARE_FINAL_TYPE(XojToolbarListItem, xoj_toolbar_list_item, XOJ, TOOLBAR_LIST_ITEM, GObject)

struct _XojToolbarListItem {
    GObject parent_instance;
    gchar* name;
    ToolbarData* data;
    gboolean isHeader;
    gboolean editable;
};

G_DEFINE_FINAL_TYPE(XojToolbarListItem, xoj_toolbar_list_item, G_TYPE_OBJECT)

static void xoj_toolbar_list_item_finalize(GObject* obj) {
    auto* self = XOJ_TOOLBAR_LIST_ITEM(obj);
    g_free(self->name);
    G_OBJECT_CLASS(xoj_toolbar_list_item_parent_class)->finalize(obj);
}

static void xoj_toolbar_list_item_class_init(XojToolbarListItemClass* klass) {
    G_OBJECT_CLASS(klass)->finalize = xoj_toolbar_list_item_finalize;
}

static void xoj_toolbar_list_item_init(XojToolbarListItem* self) {
    self->name = nullptr;
    self->data = nullptr;
    self->isHeader = FALSE;
    self->editable = FALSE;
}

static xoj::util::GObjectSPtr<XojToolbarListItem> makeToolbarListItem(const char* name, ToolbarData* data,
                                                                      bool isHeader, bool editable) {
    auto* item = XOJ_TOOLBAR_LIST_ITEM(g_object_new(XOJ_TYPE_TOOLBAR_LIST_ITEM, nullptr));
    item->name = g_strdup(name);
    item->data = data;
    item->isHeader = isHeader ? TRUE : FALSE;
    item->editable = editable ? TRUE : FALSE;
    return xoj::util::GObjectSPtr<XojToolbarListItem>(item, xoj::util::adopt);
}

static xoj::util::GObjectSPtr<GListStore> createStore(ToolbarModel* tb) {
    xoj_assert(tb);
    xoj::util::GObjectSPtr<GListStore> store(g_list_store_new(XOJ_TYPE_TOOLBAR_LIST_ITEM), xoj::util::adopt);

    g_list_store_append(store.get(), makeToolbarListItem(_("Predefined"), nullptr, true, false).get());
    for (const auto& data: tb->getToolbars()) {
        if (data->isPredefined()) {
            g_list_store_append(store.get(),
                                makeToolbarListItem(data->getName().c_str(), data.get(), false, false).get());
        }
    }

    g_list_store_append(store.get(), makeToolbarListItem(_("Customized"), nullptr, true, false).get());
    for (const auto& data: tb->getToolbars()) {
        if (!data->isPredefined()) {
            g_list_store_append(store.get(),
                                makeToolbarListItem(data->getName().c_str(), data.get(), false, true).get());
        }
    }
    return store;
}

static constexpr const char* EDIT_LABEL_ITEM_KEY = "xoj-toolbar-item";

static void onEditableLabelChanged(GtkEditable* editable, gpointer) {
    auto* item = static_cast<XojToolbarListItem*>(g_object_get_data(G_OBJECT(editable), EDIT_LABEL_ITEM_KEY));
    if (!item || !item->data) {
        return;
    }
    const char* newText = gtk_editable_get_text(editable);
    g_free(item->name);
    item->name = g_strdup(newText);
    item->data->setName(newText);
}

static void setupListItem(GtkSignalListItemFactory*, GtkListItem* listItem, gpointer) {
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_margin_start(box, 6);
    gtk_widget_set_margin_end(box, 6);
    gtk_widget_set_margin_top(box, 3);
    gtk_widget_set_margin_bottom(box, 3);

    GtkWidget* label = gtk_label_new(nullptr);
    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_widget_set_hexpand(label, true);
    gtk_box_append(GTK_BOX(box), label);

    GtkWidget* editLabel = gtk_editable_label_new("");
    gtk_widget_set_hexpand(editLabel, true);
    g_signal_connect(editLabel, "changed", G_CALLBACK(onEditableLabelChanged), nullptr);
    gtk_box_append(GTK_BOX(box), editLabel);

    gtk_list_item_set_child(listItem, box);
}

static void bindListItem(GtkSignalListItemFactory*, GtkListItem* listItem, gpointer) {
    auto* item = XOJ_TOOLBAR_LIST_ITEM(gtk_list_item_get_item(listItem));
    GtkWidget* box = gtk_list_item_get_child(listItem);
    GtkWidget* label = gtk_widget_get_first_child(box);
    GtkWidget* editLabel = gtk_widget_get_next_sibling(label);

    g_object_set_data(G_OBJECT(editLabel), EDIT_LABEL_ITEM_KEY, nullptr);

    if (item->isHeader) {
        gtk_list_item_set_selectable(listItem, false);
        gtk_list_item_set_activatable(listItem, false);
        auto escaped = xoj::util::OwnedCString::assumeOwnership(g_markup_escape_text(item->name, -1));
        std::string markup = std::string("<b>") + escaped.get() + "</b>";
        gtk_label_set_markup(GTK_LABEL(label), markup.c_str());
        gtk_widget_set_visible(label, true);
        gtk_widget_set_visible(editLabel, false);
    } else if (!item->editable) {
        gtk_list_item_set_selectable(listItem, true);
        gtk_list_item_set_activatable(listItem, true);
        gtk_label_set_text(GTK_LABEL(label), item->name);
        gtk_widget_set_visible(label, true);
        gtk_widget_set_visible(editLabel, false);
    } else {
        gtk_list_item_set_selectable(listItem, true);
        gtk_list_item_set_activatable(listItem, true);
        gtk_editable_set_text(GTK_EDITABLE(editLabel), item->name);
        g_object_set_data(G_OBJECT(editLabel), EDIT_LABEL_ITEM_KEY, item);
        gtk_widget_set_visible(label, false);
        gtk_widget_set_visible(editLabel, true);
    }
}

static void unbindListItem(GtkSignalListItemFactory*, GtkListItem* listItem, gpointer) {
    GtkWidget* box = gtk_list_item_get_child(listItem);
    if (!box) {
        return;
    }
    GtkWidget* label = gtk_widget_get_first_child(box);
    GtkWidget* editLabel = gtk_widget_get_next_sibling(label);
    if (editLabel) {
        g_object_set_data(G_OBJECT(editLabel), EDIT_LABEL_ITEM_KEY, nullptr);
    }
}

}  // namespace

ToolbarManageDialog::ToolbarManageDialog(GladeSearchpath* gladeSearchPath, ToolbarModel* tbModel,
                                         std::function<void()> callback):
        tbModel(tbModel), store(createStore(tbModel)), callback(callback) {
    Builder builder(gladeSearchPath, UI_FILE);
    window.reset(GTK_WINDOW(builder.get(UI_DIALOG_NAME)));
    listView = GTK_LIST_VIEW(builder.get("toolbarList"));
    copyButton = builder.get("btCopy");
    deleteButton = builder.get("btDelete");

    selection.reset(gtk_single_selection_new(G_LIST_MODEL(g_object_ref(this->store.get()))), xoj::util::adopt);
    gtk_single_selection_set_autoselect(selection.get(), false);
    gtk_single_selection_set_can_unselect(selection.get(), true);
    gtk_single_selection_set_selected(selection.get(), GTK_INVALID_LIST_POSITION);

    xoj::util::GObjectSPtr<GtkListItemFactory> factory(gtk_signal_list_item_factory_new(), xoj::util::adopt);
    g_signal_connect(factory.get(), "setup", G_CALLBACK(setupListItem), nullptr);
    g_signal_connect(factory.get(), "bind", G_CALLBACK(bindListItem), nullptr);
    g_signal_connect(factory.get(), "unbind", G_CALLBACK(unbindListItem), nullptr);

    gtk_list_view_set_model(listView, GTK_SELECTION_MODEL(selection.get()));
    gtk_list_view_set_factory(listView, factory.get());

    g_signal_connect(selection.get(), "notify::selected-item", G_CALLBACK(selectionChangedCallback), this);

    g_signal_connect(builder.get("btNew"), "clicked", G_CALLBACK(buttonNewCallback), this);
    g_signal_connect(deleteButton, "clicked", G_CALLBACK(buttonDeleteCallback), this);
    g_signal_connect(copyButton, "clicked", G_CALLBACK(buttonCopyCallback), this);

    g_signal_connect_swapped(builder.get("btClose"), "clicked", G_CALLBACK(gtk_window_close), this->window.get());
}

ToolbarManageDialog::~ToolbarManageDialog() { this->callback(); }

void ToolbarManageDialog::buttonNewCallback(GtkButton* button, ToolbarManageDialog* dlg) {
    auto data = std::make_unique<ToolbarData>(false);
    data->setName(_("New"));
    data->setId("custom");
    dlg->tbModel->initCopyNameId(data.get());
    dlg->addToolbarData(std::move(data));
}

void ToolbarManageDialog::buttonDeleteCallback(GtkButton* button, ToolbarManageDialog* dlg) {
    ToolbarData* selected = dlg->getSelectedEntry();
    if (selected == nullptr) {
        return;
    }

    guint nItems = g_list_model_get_n_items(G_LIST_MODEL(dlg->store.get()));
    for (guint i = 0; i < nItems; ++i) {
        xoj::util::GObjectSPtr<XojToolbarListItem> item(
                XOJ_TOOLBAR_LIST_ITEM(g_list_model_get_item(G_LIST_MODEL(dlg->store.get()), i)), xoj::util::adopt);
        if (item->data == selected) {
            g_list_store_remove(dlg->store.get(), i);
            break;
        }
    }

    dlg->tbModel->remove(selected);
    dlg->updateSelectionData();
}

void ToolbarManageDialog::buttonCopyCallback(GtkButton* button, ToolbarManageDialog* dlg) {
    ToolbarData* selected = dlg->getSelectedEntry();
    if (selected == nullptr) {
        return;
    }

    auto data = std::make_unique<ToolbarData>(*selected);
    dlg->tbModel->initCopyNameId(data.get());
    dlg->addToolbarData(std::move(data));
}

void ToolbarManageDialog::addToolbarData(std::unique_ptr<ToolbarData> tbd) {
    auto* data = this->tbModel->add(std::move(tbd));

    g_list_store_append(this->store.get(), makeToolbarListItem(data->getName().c_str(), data, false, true).get());

    guint newPos = g_list_model_get_n_items(G_LIST_MODEL(this->store.get())) - 1;
    gtk_single_selection_set_selected(this->selection.get(), newPos);
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_list_view_scroll_to(this->listView, newPos,
                            static_cast<GtkListScrollFlags>(GTK_LIST_SCROLL_SELECT | GTK_LIST_SCROLL_FOCUS), nullptr);
#endif
}

void ToolbarManageDialog::entrySelected(ToolbarData* data) {
    if (data == nullptr) {
        gtk_widget_set_sensitive(copyButton, false);
        gtk_widget_set_sensitive(deleteButton, false);
    } else {
        gtk_widget_set_sensitive(copyButton, true);
        gtk_widget_set_sensitive(deleteButton, !data->isPredefined());
    }
}

auto ToolbarManageDialog::getSelectedEntry() -> ToolbarData* {
    gpointer obj = gtk_single_selection_get_selected_item(selection.get());
    if (!obj) {
        return nullptr;
    }
    return XOJ_TOOLBAR_LIST_ITEM(obj)->data;
}

void ToolbarManageDialog::updateSelectionData() { entrySelected(getSelectedEntry()); }

void ToolbarManageDialog::selectionChangedCallback(GObject*, GParamSpec*, ToolbarManageDialog* dlg) {
    dlg->updateSelectionData();
}
