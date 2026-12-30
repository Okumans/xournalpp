#include "PanelPage.h"

#include <utility>  // for move

#include "control/Control.h"                 // for Control
#include "gui/toolbarMenubar/ToolbarIcon.h"  // for newToolbarIcon
#include "gui/widgets/RowList.h"             // for RowList
#include "util/GtkUtil.h"                    // for setAccessibleLabel

namespace xoj::sidebar {

namespace {
constexpr int ICON_SIZE = 16;
constexpr const char* COMMAND_ID = "xoj-command";

void describeButton(GtkWidget* button, const CommandSpec& command) {
    gtk_widget_set_tooltip_text(button, (command.description.empty() ? command.label : command.description).c_str());
    xoj::util::gtk::setAccessibleLabel(button, command.label.c_str());
}
}  // namespace

PanelPage::PanelPage(Control* control, std::unique_ptr<xoj::gui::RowList> contents,
                     const std::vector<std::string>& buttonIds):
        AbstractSidebarPage(control),
        widget(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), xoj::util::adopt),
        contents(std::move(contents)),
        buttons(GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2))) {
    gtk_box_append(GTK_BOX(widget.get()), this->contents->getWidget());
    gtk_widget_add_css_class(GTK_WIDGET(buttons), "sidebar-action-bar");
    gtk_widget_set_visible(GTK_WIDGET(buttons), false);
    gtk_box_append(GTK_BOX(widget.get()), GTK_WIDGET(buttons));
    CommandRegistry& commands = control->getCommands();
    for (const std::string& id: buttonIds) {
        if (const Command* command = commands.find(id)) {
            addButton(*command);
        }
    }
    listening = commands.listen(*this);
}

PanelPage::~PanelPage() = default;

void PanelPage::addButton(const Command& command) {
    GtkWidget* button = command.spec.checked ? gtk_toggle_button_new() : gtk_button_new();
    gtk_widget_add_css_class(button, "flat");
    GtkWidget* icon = xoj::toolbar::newToolbarIcon(command.spec.icon.c_str());
    gtk_image_set_pixel_size(GTK_IMAGE(icon), ICON_SIZE);
    gtk_button_set_child(GTK_BUTTON(button), icon);
    gtk_actionable_set_action_name(GTK_ACTIONABLE(button), command.action.c_str());
    describeButton(button, command.spec);
    g_object_set_data_full(G_OBJECT(button), COMMAND_ID, g_strdup(command.spec.id.c_str()), g_free);
    gtk_box_append(buttons, button);
    gtk_widget_set_visible(GTK_WIDGET(buttons), true);
}

GtkWidget* PanelPage::findButton(const Command& command) const {
    GtkWidget* button = gtk_widget_get_first_child(GTK_WIDGET(buttons));
    while (button && command.spec.id != static_cast<const char*>(g_object_get_data(G_OBJECT(button), COMMAND_ID))) {
        button = gtk_widget_get_next_sibling(button);
    }
    return button;
}

void PanelPage::commandRemoved(const Command& command) {
    if (GtkWidget* button = findButton(command)) {
        gtk_box_remove(buttons, button);
        gtk_widget_set_visible(GTK_WIDGET(buttons), gtk_widget_get_first_child(GTK_WIDGET(buttons)) != nullptr);
    }
}

void PanelPage::commandLabelChanged(const Command& command) {
    if (GtkWidget* button = findButton(command)) {
        describeButton(button, command.spec);
    }
}

}  // namespace xoj::sidebar
