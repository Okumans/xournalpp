#include "DeviceListDialog.h"

#include <adwaita.h>
#include <gtk/gtk.h>

#include "control/settings/Settings.h"
#include "gui/Builder.h"

#include "DeviceClassConfigGui.h"

constexpr auto UI_FILE_NAME = "deviceList.ui";
constexpr auto UI_MAIN_ID = "deviceListDialog";

DeviceListDialog::DeviceListDialog(GladeSearchpath* gladeSearchPath, Settings* settings): settings(settings) {

    Builder builder(gladeSearchPath, UI_FILE_NAME);
    window.reset(GTK_WINDOW(builder.get(UI_MAIN_ID)));

    auto deviceList = DeviceListHelper::getDeviceList(settings);
    auto* group = ADW_PREFERENCES_GROUP(builder.get("deviceGroup"));
    this->deviceClassConfigs.reserve(deviceList.size());
    GtkWidget* firstRow = nullptr;
    for (const InputDevice& inputDevice: deviceList) {
        // DeviceClassConfigGui builds one boxed list per device. Collect the combo rows into a single list instead,
        // so that the devices read as one group: build into a scratch box and move the row over.
        GtkWidget* scratch = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        g_object_ref_sink(scratch);
        auto& entry = this->deviceClassConfigs.emplace_back(gladeSearchPath, GTK_BOX(scratch), settings);
        entry.setDevice(inputDevice);

        GtkWidget* list = gtk_widget_get_first_child(scratch);
        GtkWidget* row = list ? gtk_widget_get_first_child(list) : nullptr;
        // GtkListBox wraps rows it did not create itself: ADW_IS_PREFERENCES_ROW(row) holds for our AdwComboRow
        if (GTK_IS_LIST_BOX(list) && row && ADW_IS_PREFERENCES_ROW(row)) {
            g_object_ref(row);
            gtk_list_box_remove(GTK_LIST_BOX(list), row);
            // "Class of device" under every single device is noise: the group description says it once
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row), nullptr);
            adw_preferences_group_add(group, row);
            g_object_unref(row);
            if (!firstRow) {
                firstRow = row;
            }
        }
        g_object_unref(scratch);
    }

    auto* stack = GTK_STACK(builder.get("contentStack"));
    gtk_stack_set_visible_child_name(stack, deviceList.empty() ? "empty" : "list");

    // Start on the first device: changing a class is what this window is for
    GtkWidget* initialFocus = firstRow ? firstRow : builder.get("btCancel");
    gtk_window_set_focus(window.get(), initialFocus);
    g_signal_connect(window.get(), "map", G_CALLBACK(+[](GtkWidget* w, gpointer f) {
                         gtk_widget_grab_focus(GTK_WIDGET(f));
                         g_signal_handlers_disconnect_by_data(w, f);
                     }),
                     initialFocus);

    g_signal_connect_swapped(builder.get("btCancel"), "clicked", G_CALLBACK(gtk_window_close), this->window.get());
    g_signal_connect_swapped(builder.get("btOk"), "clicked", G_CALLBACK(+[](DeviceListDialog* self) {
                                 self->saveSettings();
                                 gtk_window_close(self->window.get());
                             }),
                             this);
}

void DeviceListDialog::saveSettings() {
    this->settings->transactionStart();
    for (auto& deviceClassConfigGui: this->deviceClassConfigs) {
        deviceClassConfigGui.saveSettings();
    }
    this->settings->transactionEnd();
}
