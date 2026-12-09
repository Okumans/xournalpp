#include "DeviceClassConfigGui.h"

#include <string>  // for allocator, char_traits

#include "control/DeviceListHelper.h"        // for InputDevice
#include "control/settings/Settings.h"       // for Settings
#include "control/settings/SettingsEnums.h"  // for InputDeviceTypeOption
#include "gui/Builder.h"                     // for Builder
#include "util/Assert.h"                     // for xoj_assert

class GladeSearchpath;

constexpr auto UI_FILE = "settingsDeviceClassConfig.ui";
constexpr auto UI_WIDGET_NAME = "deviceClassBox";

DeviceClassConfigGui::DeviceClassConfigGui(GladeSearchpath* gladeSearchPath, GtkBox* box, Settings* settings,
                                           bool showApplyBtn):
        settings(settings) {
    Builder builder(gladeSearchPath, UI_FILE);
    gtk_box_append(box, builder.get(UI_WIDGET_NAME));  // box takes ownership of it all!

    this->labelDevice = builder.get("labelDevice");
    this->cbDeviceClass = builder.get("cbDeviceClass");
    auto* applyBtn = builder.get("btnApply");

    gtk_widget_set_visible(applyBtn, showApplyBtn);
    if (showApplyBtn) {
        g_signal_connect(applyBtn, "clicked", G_CALLBACK(+[](GtkButton*, gpointer d) {
                             static_cast<DeviceClassConfigGui*>(d)->saveSettings();
                         }),
                         this);
    }
}

DeviceClassConfigGui::~DeviceClassConfigGui() = default;

void DeviceClassConfigGui::setDevice(const InputDevice& d) {
    this->device = d;
    gtk_label_set_text(GTK_LABEL(this->labelDevice), (device.getName() + " (" + device.getType() + ")").c_str());

    loadSettings();
}

void DeviceClassConfigGui::loadSettings() {
    // Get device class of device if available
    // Dropdown order in settingsDeviceClassConfig.ui matches InputDeviceTypeOption (0..4):
    // 0: Disabled, 1: Mouse, 2: Pen, 3: Eraser, 4: Touchscreen
    InputDeviceTypeOption deviceType =
            this->settings->getDeviceClassForDevice(this->device.getName(), this->device.getSource());
    guint idx = static_cast<guint>(deviceType);
    if (idx > static_cast<guint>(InputDeviceTypeOption::Touchscreen)) {
        idx = 0;
    }
    gtk_drop_down_set_selected(GTK_DROP_DOWN(this->cbDeviceClass), idx);
}

void DeviceClassConfigGui::saveSettings() {
    guint selected = gtk_drop_down_get_selected(GTK_DROP_DOWN(this->cbDeviceClass));
    xoj_assert(selected != GTK_INVALID_LIST_POSITION);
    auto deviceClass = static_cast<InputDeviceTypeOption>(selected);
    this->settings->setDeviceClassForDevice(this->device.getName(), this->device.getSource(), deviceClass);
}
