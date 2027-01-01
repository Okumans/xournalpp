/*
 * Xournal++
 *
 * The kinds of blocks, each in a file with what belongs to it
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "BlockReader.h"  // for BlockKind

namespace xoj::blocks {

extern const BlockKind LABEL_BLOCK;
extern const BlockKind BUTTON_BLOCK;
extern const BlockKind ROW_BLOCK;
extern const BlockKind COLUMN_BLOCK;
extern const BlockKind SPACE_BLOCK;
extern const BlockKind LIST_BLOCK;
extern const BlockKind MESSAGES_BLOCK;
extern const BlockKind PICTURE_BLOCK;
extern const BlockKind PROGRESS_BLOCK;
extern const BlockKind DRAWING_BLOCK;

/// The block of a field, for each of fieldKinds(), and for a setting
std::shared_ptr<Block> readFieldBlock(BlockReader& reader);
std::shared_ptr<Block> makeFieldBlock(FieldPart part, bool enabled);

}  // namespace xoj::blocks
