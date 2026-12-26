/*
 * Xournal++
 *
 * The toolbar button of a command which was added while the program runs
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string

#include <gtk/gtk.h>  // for GtkEntryBuffer

#include "util/raii/GObjectSPtr.h"

#include "ToolButton.h"  // for ToolButton

struct Command;

class CommandToolButton final: public ToolButton {
public:
    explicit CommandToolButton(const Command& command);
    ~CommandToolButton() override = default;

    bool isFor(const Command& command) const;
    /// See CommandGroup::id
    const std::string& getGroup() const { return group; }

    /// Shows the present label and description
    void update(const Command& command);

protected:
    xoj::util::WidgetSPtr createItem(bool horizontal) override;

private:
    std::string group;
    /// Only an object with a text property: the tooltips of all buttons are bound to it
    xoj::util::GObjectSPtr<GtkEntryBuffer> tooltip;
};
