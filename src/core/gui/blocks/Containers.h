/*
 * Xournal++
 *
 * The blocks which hold other blocks, and the list: what a panel is made of
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <memory>   // for shared_ptr
#include <string>   // for string
#include <vector>   // for vector

#include "gui/widgets/ListContents.h"  // for ListContents, ListRow

#include "Block.h"   // for Block, Blocks, BlockState
#include "Layout.h"  // for BoxLook

namespace xoj::blocks {

class BlockReader;
struct Hue;

/// What stands behind the rows of a list, such as the tables of a script
class RowActions {
public:
    virtual ~RowActions() = default;
    virtual void run(const std::string& row) const = 0;
    virtual void toggle(const std::string& row, bool on) const = 0;
};

struct ListState final: public BlockState {
    const std::shared_ptr<xoj::gui::ListContents> rows = std::make_shared<xoj::gui::ListContents>();
    std::shared_ptr<const RowActions> actions;  ///< Those of the newest block
};

struct ListSpec {
    std::string name;  ///< For the screen reader
    std::string empty;
    std::vector<xoj::gui::ListRow> rows;
    size_t notShown = 0;
    std::shared_ptr<const RowActions> actions;
    /// As the list of a tab, which the list is if it is all there is: it takes all room, and its rows are as there
    bool asTab = false;
};

std::shared_ptr<Block> makeList(std::string id, ListSpec spec);
/// Blocks from top to bottom. With `grows`, it takes the room which is left and scrolls
std::shared_ptr<Block> makeColumn(std::string id, Blocks children, BoxLook look, bool grows = false);
/// A dimmed label, for what the app says in a panel
std::shared_ptr<const Block> makeNote(std::string id, std::string text);
/// "background" of a row or a column: a hue of the table. It brings a padding of `md`, so read it before readBoxLook()
void readBackground(BlockReader& reader, BoxLook& look);
/// Gives the widget the background `now` in place of `shown`, which is set to it
void showBackground(GtkWidget* widget, const char*& shown, const char* now);
/// @param option and @param wish what the author has said; @param orElse what may be said instead of a name, for the
/// message. @throw form::FormError
const Hue* findHue(const char* option, const std::string& wish, const char* orElse);
/// Takes "gap", "padding" and "align" of a column or row, over what `look` says. @throw form::FormError
void readBoxLook(BlockReader& reader, BoxLook& look);

}  // namespace xoj::blocks
