/*
 * Xournal++
 *
 * Blocks: what a script or a dialog puts into a panel, from top to bottom
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>  // for shared_ptr, unique_ptr
#include <span>    // for span
#include <string>  // for string
#include <vector>  // for vector

#include <gtk/gtk.h>  // for GtkWidget

namespace xoj::blocks {

class Block;
using Blocks = std::vector<std::shared_ptr<const Block>>;

/// What a block keeps beside its widget, so that it is there without one too. It lives as long as the block
class BlockState {
public:
    virtual ~BlockState() = default;
};

/// What a block gets from the view which shows it
class BlockHost {
public:
    virtual ~BlockHost() = default;
    /// Takes the keyboard out of the blocks: the user has pressed Escape
    virtual void leave() = 0;
    /// The block which had the keyboard has no use for it any more
    virtual void lostKeyboard() = 0;
};

/// Stays as long as the id and the kind of its block are the same
class BlockWidget {
public:
    virtual ~BlockWidget() = default;
    virtual GtkWidget* widget() const = 0;
    /// Makes the widget show what the block says
    virtual void update(const Block& now) = 0;
    /// Where the blocks inside of this one go, if it has any
    virtual GtkBox* childBox() { return nullptr; }
    /// Whether the keyboard may go there by itself
    virtual bool takesKeyboard() const { return false; }
};

/// Checked and unchangeable. It exists without a widget
class Block {
public:
    virtual ~Block() = default;

    std::string kind;  ///< The name in the table
    std::string id;    ///< Once among all blocks of the contents, also if the author gave none

    virtual std::unique_ptr<BlockWidget> makeWidget(BlockHost& host,
                                                    const std::shared_ptr<BlockState>& state) const = 0;
    virtual std::span<const std::shared_ptr<const Block>> children() const { return {}; }

    virtual std::shared_ptr<BlockState> makeState() const { return nullptr; }
    virtual void updateState(BlockState&) const {}
};

}  // namespace xoj::blocks
