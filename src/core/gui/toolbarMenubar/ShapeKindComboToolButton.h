/*
 * Xournal++
 *
 * Toolbar item for the Shape tool: a button selecting the Shape tool with the current kind of shape and a dropdown
 * to pick the kind
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>
#include <memory>
#include <string>

#include "control/ShapeToolKind.h"  // for ShapeToolKind, SHAPE_TOOL_KIND_COUNT
#include "control/actions/ActionRef.h"
#include "util/raii/GObjectSPtr.h"  // for WidgetSPtr

#include "AbstractToolItem.h"  // for AbstractToolItem

class ActionDatabase;
class IconNameHelper;
class ToolHandler;

class ShapeKindComboToolButton: public AbstractToolItem {
public:
    struct Entry {
        std::string name;
        std::string icon;
        ActionRef gAction;
        std::string fullActionName;
    };
    using Entries = std::array<Entry, SHAPE_TOOL_KIND_COUNT>;

    ShapeKindComboToolButton(std::string id, IconNameHelper& icons, const ActionDatabase& db,
                             const ToolHandler& toolHandler);
    ~ShapeKindComboToolButton() override;

    std::string getToolDisplayName() const override;

protected:
    xoj::util::WidgetSPtr createItem(bool horizontal) override;
    GtkWidget* getNewToolIcon() const override;

private:
    std::shared_ptr<const Entries> entries;
    const ToolHandler& toolHandler;
    std::string iconName;
    std::string description;
};
