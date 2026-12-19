/*
 * Xournal++
 *
 * Select-tool behaviour of strokes
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "ElementInteraction.h"

namespace xoj::interaction {

/// Classic hit rule (DEFAULT_HIT_RADIUS); a double-click does nothing.
class StrokeInteraction final: public ElementInteraction {};

}  // namespace xoj::interaction
