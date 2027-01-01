/*
 * Xournal++
 *
 * Shows the blocks of a panel
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>     // for function
#include <memory>         // for shared_ptr, unique_ptr
#include <string>         // for string
#include <unordered_map>  // for unordered_map

#include <gtk/gtk.h>  // for GtkWidget

#include "util/raii/AliveFlag.h"    // for AliveFlag
#include "util/raii/GObjectSPtr.h"  // for WidgetSPtr
#include "util/raii/GSourceURef.h"  // for GSourceURef

#include "Block.h"  // for Block, BlockHost, BlockWidget

namespace xoj::blocks {

/// Before a mark of a text is given back: see the definition. Does nothing but on X11
void letServerTimePass(GtkWidget* widget);

class BlockContents;
class ButtonKeys;

/**
 * The only one which compares, moves and removes the widgets of blocks. A block with the same id and kind as before
 * keeps its widget. It knows neither the sidebar nor any script.
 *
 * What changes in the contents is shown before the next frame, only the last of it, and only while the view is on
 * screen.
 */
class BlockView final: private BlockHost {
public:
    /// @param leave takes the keyboard out of the view
    BlockView(std::shared_ptr<BlockContents> contents, std::function<void()> leave);
    ~BlockView() override;
    BlockView(const BlockView&) = delete;
    BlockView& operator=(const BlockView&) = delete;

    GtkWidget* getWidget() const { return root.get(); }

private:
    struct Shown {
        std::unique_ptr<BlockWidget> widget;
        std::shared_ptr<BlockState> state;  ///< What the widget was made for
        std::string in;                     ///< The key of the block which holds it. Empty: the view itself
    };
    /// What becomes of the widget of a block when other contents are shown
    enum class Fate {
        STAYS,
        CARRIED,  ///< It stays in its box, but that moves, or what the box is in
        MOVES,    ///< It goes into another box, also if that is a new one for the same block
        MADE,     ///< There is none yet, or it cannot show the block
    };
    /// Of each block of the contents, by its key. A widget whose block is not among them goes
    using Fates = std::unordered_map<std::string, Fate>;

    void activate(const std::string& key) override;
    void userChanged(const std::string& key, const json::Value& value, const form::PickedFile* picked) override;
    void userLeft(const std::string& key) override;
    void recheckFields() override;
    json::Object values() const override;
    void leave() override { leaveView(); }
    void lostKeyboard() override;
    int getPanelWidth() const override { return panelWidth; }
    void notePanelWidth(int width) override;

    /// Escape leaves the view, and a held key presses one button only
    void addKeys();
    bool keyPressed(guint key);

    /// Calls `fn` for the field of each block which has one, in their order
    void forEachField(const Block& block, const std::function<void(form::FormItem&)>& fn) const;
    /// What is typed and not finished becomes the value
    void commitFields();
    /// Asks all fields. @return whether none is refused; else the first such one has the keyboard
    bool validateFields();
    /// The block which was asked to have the keyboard gets it
    void giveRequestedFocus();

    void scheduleUpdate();
    void update();
    static gboolean updateLater(gpointer self);
    /// Whether a widget at which the user is would be taken out of its box
    bool wouldDisturb(const Fates& fates) const;
    /// Decided once, before anything is changed: all of update() goes by it
    Fates decide(const Block* content) const;
    /// Takes each widget out of its box which does not stay there, so that none is ever put into itself
    void takeOut(const Fates& fates);
    /// Tells screen readers what is new
    void sayNews(const Block& block);
    /// The widget of the block, made and updated as needed, with those inside of it
    GtkWidget* show(const std::shared_ptr<const Block>& block, const std::string& in);
    /// Puts the widgets of the blocks into the box, in their order. @param in the key of the block with this box
    void arrange(GtkBox* box, const std::string& in, std::span<const std::shared_ptr<const Block>> blocks, Align align);
    /// The first block which can have the keyboard gets it
    bool focusFirst(GtkWidget* from);

    std::shared_ptr<BlockContents> contents;
    std::function<void()> leaveView;
    xoj::util::WidgetSPtr root;                      ///< Scrolls if the blocks are too high
    GtkWidget* holder;                               ///< In it, with the content
    int panelWidth = 240;                            ///< Until the first layout says
    int laidOutFor;                                  ///< The widthClass() by which all blocks were measured
    xoj::util::GSourceURef relayout;
    std::unordered_map<std::string, Shown> widgets;  ///< By key
    std::shared_ptr<const Block> shown;              ///< Held: the widgets refer to its blocks
    xoj::util::GSourceURef waiting;                  ///< While an update waits for a widget at which the user is
    xoj::util::GSourceURef pending;
    xoj::util::AliveFlag alive;
    std::unique_ptr<ButtonKeys> buttonKeys;  ///< The keys of the buttons
};

}  // namespace xoj::blocks
