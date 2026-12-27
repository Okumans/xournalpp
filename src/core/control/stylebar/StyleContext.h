/*
 * Xournal++
 *
 * What the style bar reads and changes in the program
 *
 * @license GNU GPLv2 or later
 */

#pragma once

class Settings;
class StyleController;
class ToolController;
class ToolHandler;
class ToolUi;

namespace xoj::stylebar {

/// All of them live longer than the bar
struct StyleContext {
    ToolHandler& tools;
    Settings& settings;
    StyleController& style;
    ToolController& toolController;
    /// The selection and the text editor
    ToolUi& ui;
};

}  // namespace xoj::stylebar
