#include "PluginPlaceholderLabel.h"

#include <algorithm>  // for std::replace

#include "gui/toolbarMenubar/ToolbarIcon.h"
#include "control/commands/PlaceholderRegistry.h"  // for Placeholder

#include "config-features.h"

#ifdef ENABLE_PLUGINS

namespace {
void onPlaceholderLabelFinalized(gpointer userData, GObject* whereTheObjectWas) {
    auto* self = static_cast<PluginPlaceholderLabel*>(userData);
    self->onLabelDestroyed(reinterpret_cast<GtkWidget*>(whereTheObjectWas));
}
}  // namespace

PluginPlaceholderLabel::PluginPlaceholderLabel(const Placeholder& placeholder):
        AbstractToolItem(placeholder.id, Category::PLUGINS),
        description(placeholder.description),
        value(placeholder.value) {}

PluginPlaceholderLabel::~PluginPlaceholderLabel() {
    for (auto* label: labelWidgets) {
        if (GTK_IS_WIDGET(label)) {
            g_object_weak_unref(G_OBJECT(label), onPlaceholderLabelFinalized, this);
        }
    }
    labelWidgets.clear();
}

void PluginPlaceholderLabel::onLabelDestroyed(GtkWidget* widget) {
    labelWidgets.erase(std::remove(labelWidgets.begin(), labelWidgets.end(), widget), labelWidgets.end());
}

auto PluginPlaceholderLabel::sanitizeText(const std::string& text) const -> std::string {
    std::string sanitized = text;
    std::replace(sanitized.begin(), sanitized.end(), '\n', ' ');
    std::replace(sanitized.begin(), sanitized.end(), '\r', ' ');
    return sanitized;
}

auto PluginPlaceholderLabel::getDisplayText() const -> std::string {
    // Without a value: the id as the script has it
    constexpr std::string_view PREFIX = "Plugin::";
    return sanitizeText(!value.empty()                                    ? value :
                        id.starts_with(PREFIX) ? id.substr(PREFIX.size()) : id);
}

auto PluginPlaceholderLabel::createItem(bool) -> xoj::util::WidgetSPtr {
    const std::string labelText = getDisplayText();

    xoj::util::WidgetSPtr item(gtk_label_new(labelText.c_str()), xoj::util::adopt);
    GtkWidget* rawLabel = item.get();
    labelWidgets.push_back(rawLabel);
    gtk_widget_set_size_request(rawLabel, 200, -1);
    gtk_label_set_ellipsize(GTK_LABEL(rawLabel), PANGO_ELLIPSIZE_END);

    // Remove label from vector when finalized
    g_object_weak_ref(G_OBJECT(rawLabel), onPlaceholderLabelFinalized, this);
    return item;
}

void PluginPlaceholderLabel::setText(const std::string& text) {
    value = text;
    const std::string displayText = getDisplayText();

    for (auto* label: labelWidgets) {
        if (GTK_IS_WIDGET(label)) {
            gtk_label_set_text(GTK_LABEL(label), displayText.c_str());
            gtk_widget_queue_draw(label);
        }
    }
}

auto PluginPlaceholderLabel::getToolDisplayName() const -> std::string { return this->description; }

auto PluginPlaceholderLabel::getNewToolIcon() const -> GtkWidget* {
    return xoj::toolbar::newToolbarIcon("dialog-information");
}

#endif /* ENABLE_PLUGINS */
