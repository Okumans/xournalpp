/*
 * Xournal++
 *
 * Select-tool behaviour of images
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "ElementInteraction.h"

namespace xoj::interaction {

/// Classic hit rule (CLASSIC_PICK_RADIUS, CLASSIC_ACTIVATE_RADIUS); a double-click does nothing.
class ImageInteraction final: public ElementInteraction {};

}  // namespace xoj::interaction
