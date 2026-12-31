/*
 * Xournal++
 *
 * The block "messages": the view of a chat
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t

namespace xoj::blocks {

/// How often the width of a message of the user was measured: each text is measured once for each width
size_t countBubbleMeasures();

}  // namespace xoj::blocks
