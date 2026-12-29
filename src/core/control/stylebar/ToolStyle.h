/*
 * Xournal++
 *
 * What the style row offers for a tool: which options it shows, and what changing one does
 *
 * @license GNU GPLv2 or later
 */

#pragma once

class Tool;

namespace xoj::stylebar {

struct StyleBarState;
struct StyleContext;
struct StyleEdit;

class ToolStyle {
public:
    virtual ~ToolStyle() = default;
    /// Fills the groups and values of the row; kind, targetKey and count are set already
    virtual void state(StyleBarState& s, const StyleContext& context, const Tool& tool) const = 0;
    virtual void apply(const StyleEdit& edit, const StyleContext& context, Tool& tool) const = 0;
};

const ToolStyle& shapeStyle();
const ToolStyle& penStyle();
const ToolStyle& highlighterStyle();
const ToolStyle& eraserStyle();
const ToolStyle& textStyle();
/// The color and the width, each if the tool has it (TOOL_CAP_COLOR, TOOL_CAP_SIZE), and nothing else
const ToolStyle& colorAndWidthStyle();

}  // namespace xoj::stylebar
