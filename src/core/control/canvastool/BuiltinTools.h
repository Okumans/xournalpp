/*
 * Xournal++
 *
 * The tools of the application, one class per kind of behaviour
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>  // for unique_ptr

#include "CanvasTool.h"

namespace xoj::canvastool {

std::unique_ptr<CanvasTool> makeBuiltinTool(ToolType type);

}  // namespace xoj::canvastool
