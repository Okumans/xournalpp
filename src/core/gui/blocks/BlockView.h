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
#include <unordered_set>  // for unordered_set
#include <vector>         // for vector

#include <gtk/gtk.h>  // for GtkWidget

#include "util/raii/AliveFlag.h"    // for AliveFlag
#include "util/raii/GObjectSPtr.h"  // for WidgetSPtr
#include "util/raii/GSourceURef.h"  // for GSourceURef

#include "Block.h"  // for Block, BlockHost, BlockWidget

namespace xoj::blocks {

class BlockContents;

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
    };

    void activate(const std::string& key) override;
    void leave() override { leaveView(); }
    void lostKeyboard() override;
    int getPanelWidth() const override { return panelWidth; }
    void notePanelWidth(int width) override { panelWidth = width; }
    void say(const std::string& text) override { toSay.push_back(text); }

    /// Escape leaves the view, and a held key presses one button only
    void addKeys();
    bool keyPressed(guint key);

    void scheduleUpdate();
    void update();
    /// Takes each widget out of its box which is to be elsewhere, so that none is ever put into itself
    /// @return whether one of them had `focus` inside
    bool takeOut(const std::shared_ptr<const Block>& content, GtkWidget* focus);
    /// The widget of the block, made and updated as needed, with those inside of it
    GtkWidget* show(const std::shared_ptr<const Block>& block, std::unordered_set<std::string>& seen);
    /// Puts the widgets of the blocks into the box, in their order
    void arrange(GtkBox* box, std::span<const std::shared_ptr<const Block>> blocks, Align align,
                 std::unordered_set<std::string>& seen);
    /// The first block which can have the keyboard gets it
    bool focusFirst(GtkWidget* from);

    std::shared_ptr<BlockContents> contents;
    std::function<void()> leaveView;
    xoj::util::WidgetSPtr root;                      ///< Scrolls if the blocks are too high
    GtkWidget* holder;                               ///< In it, with the content
    int panelWidth = 240;                            ///< Until the first layout says
    std::unordered_map<guint, gint64> held;          ///< Keys which are down, and when they last said so
    std::unordered_map<std::string, Shown> widgets;  ///< By key
    std::shared_ptr<const Block> shown;              ///< Held: the widgets refer to its blocks
    std::vector<std::string> toSay;                  ///< To screen readers
    xoj::util::GSourceURef pending;
    xoj::util::AliveFlag alive;
};

}  // namespace xoj::blocks
