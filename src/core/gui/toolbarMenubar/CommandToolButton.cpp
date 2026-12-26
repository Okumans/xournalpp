#include "CommandToolButton.h"

#include "control/commands/CommandRegistry.h"  // for Command

namespace {
/// For a command without an icon of its own
constexpr const char* DEFAULT_ICON = "application-x-addon-symbolic";

const std::string& tooltipOf(const CommandSpec& spec) {
    return spec.description.empty() ? spec.label : spec.description;
}
}  // namespace

CommandToolButton::CommandToolButton(const Command& command):
        ToolButton(command.spec.toolbarName, Category::PLUGINS, command.action,
                   command.spec.icon.empty() ? DEFAULT_ICON : command.spec.icon, tooltipOf(command.spec),
                   command.spec.checked.has_value()),
        group(command.spec.group.id),
        tooltip(gtk_entry_buffer_new(description.c_str(), -1), xoj::util::adopt) {}

bool CommandToolButton::isFor(const Command& command) const { return command.action == actionName; }

void CommandToolButton::update(const Command& command) {
    description = tooltipOf(command.spec);
    gtk_entry_buffer_set_text(tooltip.get(), description.c_str(), -1);
}

auto CommandToolButton::createItem(bool horizontal) -> xoj::util::WidgetSPtr {
    auto item = ToolButton::createItem(horizontal);
    g_object_bind_property(tooltip.get(), "text", item.get(), "tooltip-text", G_BINDING_SYNC_CREATE);
    return item;
}
