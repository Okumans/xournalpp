/*
 * Xournal++
 *
 * Blocks: what a script or a dialog puts into a panel, from top to bottom
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <memory>  // for shared_ptr, unique_ptr
#include <span>    // for span
#include <string>  // for string
#include <vector>  // for vector

#include <gtk/gtk.h>  // for GtkWidget

#include "util/Json.h"  // for Object

namespace xoj::blocks {

class Block;
using Blocks = std::vector<std::shared_ptr<const Block>>;

/// Where blocks stand if there is room left
enum class Align { FILL, START, CENTER, END };

/// What the one who places a block has to know about it. No one asks which kind it is
struct Traits {
    bool growsDown = false;   ///< Takes the room which is left below
    bool shrinks = false;     ///< Can be lower than its contents, and scrolls then
    bool wantsWidth = false;  ///< In a row, it takes the room which is left, if the row is to be filled
    bool stretches = false;   ///< In a row, it takes the room which is left, always
    bool fillsWidth = false;  ///< In a column, it is as wide as that, whatever the column says about `align`
    bool fitsInRow = true;
    bool isAction = false;   ///< Something to press. Such blocks alone in a row stand in even lines
    bool keepsHeight = false;  ///< Beside something higher in a row, it is not stretched: it draws its own outline
    bool holdsNext = false;  ///< What follows belongs to it, so it stands no further away than usual
    int stepsAbove = 0;      ///< It starts something new: so many steps of the scale further from what is above
    int stepsAfter = 0;      ///< What follows it stands so many steps further away
};

/// What a block keeps beside its widget, so that it is there without one too. It lives as long as the block
class BlockState {
public:
    virtual ~BlockState() = default;
};

/// What a block does when the user asks it to. Whoever made the blocks knows what that is
class Action {
public:
    virtual ~Action() = default;
    /// @param values those of all fields of the panel, by their id
    virtual void call(const json::Object& values) const = 0;
};

/// What a block gets from the view which shows it
class BlockHost {
public:
    virtual ~BlockHost() = default;
    /// The user has pressed the block. The action of the newest block with this key is called, from the main loop
    virtual void activate(const std::string& key) = 0;
    /// Takes the keyboard out of the blocks: the user has pressed Escape
    virtual void leave() = 0;
    /// The block which had the keyboard has no use for it any more
    virtual void lostKeyboard() = 0;
    /// Of the panel: the room at the edges depends on it
    virtual int getPanelWidth() const = 0;
    virtual void notePanelWidth(int width) = 0;
};

/// Stays as long as the id and the kind of its block are the same
class BlockWidget {
public:
    virtual ~BlockWidget() = default;
    virtual GtkWidget* widget() const = 0;
    /// Whether it can show this block. If not, another one is made
    virtual bool fits(const Block&) const { return true; }
    /// Makes the widget show what the block says
    virtual void update(const Block& now) = 0;
    /// Where the blocks inside of this one go, if it has any
    virtual GtkBox* childBox() { return nullptr; }
    /// Where the blocks inside stand, across
    virtual Align childAlign() const { return Align::FILL; }
    /// Where it stands in what holds it, across
    virtual void setAlign(Align) {}
    /// Whether the keyboard may go there by itself
    virtual bool takesKeyboard() const { return false; }
    /// Before the block goes to another place, which takes the keyboard away from the widget inside which has it
    /// @return what gives it back afterwards, if it can, with what the user had there
    virtual std::function<bool()> keepKeyboard(GtkWidget* of) {
        return [of]() -> bool { return gtk_widget_grab_focus(of); };
    }
    /// What a screen reader is to say of the block as it is now. Once: then it is empty until there is something new
    virtual std::string takeNews() { return {}; }
};

/// Checked and unchangeable. It exists without a widget
class Block {
public:
    virtual ~Block() = default;

    std::string kind;  ///< The name in the table
    std::string id;    ///< Once among all blocks of the contents, also if the author gave none
    bool hasOwnId = false;  ///< The author gave the id. Else it is the place, where another block may stand next time

    virtual std::unique_ptr<BlockWidget> makeWidget(BlockHost& host, const std::string& key,
                                                    const std::shared_ptr<BlockState>& state) const = 0;
    virtual std::span<const std::shared_ptr<const Block>> children() const { return {}; }
    virtual Traits traits() const { return {}; }
    /// Whether it has room of its own at the end, so that the handle of the sidebar must not lie over it
    virtual bool hasEdges() const { return false; }
    /// What a press does, or nullptr
    virtual const Action* action() const { return nullptr; }
    /// The key which presses it while the keyboard is in the panel, a keyval of ASCII or GDK_KEY_space, or 0
    virtual guint shortcut() const { return 0; }

    virtual std::shared_ptr<BlockState> makeState() const { return nullptr; }
    virtual void updateState(BlockState&) const {}
};

}  // namespace xoj::blocks
