/*
 * Xournal++
 *
 * The table of the kinds of blocks. A further kind is a file and a line here
 *
 * @license GNU GPLv2 or later
 */

#include "Kinds.h"  // for LABEL_BLOCK...

#include <iterator>  // for begin, end

#include "BlockReader.h"  // for BlockKind, blockKinds

namespace xoj::blocks {

std::span<const BlockKind> blockKinds() {
    static const BlockKind KINDS[] = {LABEL_BLOCK, BUTTON_BLOCK, ROW_BLOCK,     COLUMN_BLOCK,
                                      SPACE_BLOCK, LIST_BLOCK,   PICTURE_BLOCK, PROGRESS_BLOCK};
    return KINDS;
}

}  // namespace xoj::blocks
