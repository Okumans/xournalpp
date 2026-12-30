/*
 * Xournal++
 *
 * A tab of the sidebar with a view of blocks, which knows nothing of the sidebar, and buttons below them
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>  // for unique_ptr
#include <string>  // for string
#include <vector>  // for vector

#include <gtk/gtk.h>  // for GtkWidget

#include "control/commands/CommandRegistry.h"  // for CommandListener
#include "util/Registration.h"                 // for Registration
#include "util/raii/GObjectSPtr.h"             // for WidgetSPtr

#include "AbstractSidebarPage.h"  // for AbstractSidebarPage

namespace xoj::blocks {
class BlockView;
}

namespace xoj::sidebar {

class PanelPage final: public AbstractSidebarPage, private CommandListener {
public:
    /// @param buttons ids of commands
    PanelPage(Control* control, std::unique_ptr<xoj::blocks::BlockView> view, const std::vector<std::string>& buttons);
    ~PanelPage() override;

    void enableSidebar() override {}
    void disableSidebar() override {}
    void layout() override {}
    bool hasData() override { return true; }
    GtkWidget* getWidget() override { return widget.get(); }

private:
    void addButton(const Command& command);
    GtkWidget* findButton(const Command& command) const;
    void commandAdded(const Command&) override {}
    void commandRemoved(const Command& command) override;
    void commandLabelChanged(const Command& command) override;

    xoj::util::WidgetSPtr widget;
    std::unique_ptr<xoj::blocks::BlockView> view;
    GtkBox* buttons = nullptr;
    xoj::util::Registration listening;
};

}  // namespace xoj::sidebar
