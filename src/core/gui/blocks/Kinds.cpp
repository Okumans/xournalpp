/*
 * Xournal++
 *
 * The table of the kinds of blocks. A further kind is a file and a line here
 *
 * @license GNU GPLv2 or later
 */

#include "Kinds.h"  // for LABEL_BLOCK...

#include <vector>  // for vector

#include "gui/form/Field.h"  // for fieldKinds

#include "BlockReader.h"  // for BlockKind, blockKinds

namespace xoj::blocks {

std::span<const BlockKind> blockKinds() {
    static const std::vector<BlockKind> KINDS = []() {
        std::vector<BlockKind> kinds = {LABEL_BLOCK, BUTTON_BLOCK,   ROW_BLOCK,     COLUMN_BLOCK,  SPACE_BLOCK,
                                        LIST_BLOCK,  MESSAGES_BLOCK, PICTURE_BLOCK, PROGRESS_BLOCK,
                                        DRAWING_BLOCK};
        // Each kind of field is a block
        for (const form::FieldKind& field: form::fieldKinds()) {
            kinds.push_back({field.name, readFieldBlock});
        }
        return kinds;
    }();
    return KINDS;
}

}  // namespace xoj::blocks
