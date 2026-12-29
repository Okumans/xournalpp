/*
 * Xournal++
 *
 * The stroke width button (a dot that opens the five sizes on demand), swapped in place for a font control while the
 * Text tool is active or a text is edited
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>  // for array
#include <memory>  // for unique_ptr
#include <string>  // for string

#include <gio/gio.h>  // for GAction

#include "control/actions/ActionRef.h"
#include "gui/toolbarMenubar/AbstractToolItem.h"

namespace xoj::canvastool {
class CanvasToolRegistry;
}

class ActionDatabase;

namespace xoj::font {
/// The common font sizes (pt) that the size shortcuts step through, and the style row's label size menu lists
inline constexpr std::array<int, 16> FONT_SIZE_STEPS{6, 8, 9, 10, 11, 12, 14, 16, 18, 20, 24, 28, 32, 36, 48, 72};
/// Steps the size of the font held by `fontAction` (Action::FONT) to the next common size up or down.
void stepSize(GAction* fontAction, int direction);
/// A text box is being edited (also from Smart Select, which stays the active tool): show the font control.
void setTextEditing(bool editing);
}  // namespace xoj::font

class SizeOrFontItem: public AbstractToolItem {
public:
    /// font: the font button shown with the Text tool.
    SizeOrFontItem(std::string id, ActionDatabase& db, const xoj::canvastool::CanvasToolRegistry& tools,
                   std::unique_ptr<AbstractToolItem> font);
    ~SizeOrFontItem() override;

    std::string getToolDisplayName() const override;
    GtkWidget* getNewToolIcon() const override;
    xoj::util::WidgetSPtr createItem(bool horizontal) override;

private:
    const xoj::canvastool::CanvasToolRegistry& tools;  ///< Says which tool writes text
    std::unique_ptr<AbstractToolItem> font;
    ActionRef selectTool;
    ActionRef fontAction;
    ActionRef sizeAction;
};
