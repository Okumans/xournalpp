/*
 * Xournal++
 *
 * A list of rows: with a mark, an icon, a second line, a box, and as many rows as you like
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>     // for size_t
#include <functional>  // for function
#include <memory>      // for shared_ptr
#include <optional>    // for optional
#include <string>         // for string
#include <unordered_map>  // for unordered_map

#include <gtk/gtk.h>  // for GtkWidget

#include "util/raii/AliveFlag.h"    // for AliveFlag
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr, WidgetSPtr
#include "util/raii/GSourceURef.h"  // for GSourceURef

namespace xoj::gui {
class ListContents;
struct ListRow;

struct RowListSpec {
    std::string name;   ///< What a screen reader calls the list
    std::string empty;  ///< The text in place of an empty list
    /// Both get the id of a row. They are called from the main loop: the list may go away meanwhile
    std::function<void(const std::string&)> run;
    std::function<void(const std::string&, bool)> toggle;
    /// Takes the keyboard: the user has pressed Escape
    std::function<void()> leave;
    /// The list had the keyboard and has no rows any more. If empty: leave()
    std::function<void()> lost;
    bool wraps = false;  ///< A name and a second line take two lines before "...", and the end of a row is never cut
};

/**
 * The box of a row shows what the row says. A click does not turn it: whoever hears of it gives the contents other
 * rows.
 *
 * What changes in the contents is shown before the next frame, all at once, and only while the list is on screen.
 */
class RowList final {
public:
    RowList(std::shared_ptr<ListContents> contents, RowListSpec spec);
    ~RowList();
    RowList(const RowList&) = delete;
    RowList& operator=(const RowList&) = delete;

    GtkWidget* getWidget() const { return widget.get(); }
    /// Another name of the list, another text in place of an empty one
    void setTexts(const std::string& name, const std::string& empty);

private:
    void makeList();

    static void setupRow(GtkListItem* item, RowList* self);
    static void bindRow(GtkListItem* item);
    static void unbindRow(GtkListItem* item);

    void scheduleUpdate();
    /// Makes the widgets show the contents
    void update();
    /// @param firstVisible see findFirstVisible(), before
    /// @return how many rows of the old list were taken out of it
    size_t replaceRows(std::optional<size_t> firstVisible);
    void updateSelection();
    /// Whether a part of this widget of a row is in sight
    bool isInSight(GtkWidget* inside) const;
    /// The place of the uppermost row of which at least the start is in sight
    std::optional<size_t> findFirstVisible() const;
    /// The row which has the keyboard, or nullptr
    const ListRow* getFocusedRow() const;

    bool keyPressed(guint key, GdkModifierType modifiers);
    void rowClicked(const std::string& id);
    void boxClicked(const ListRow& row);

    std::shared_ptr<ListContents> contents;
    RowListSpec spec;
    xoj::util::WidgetSPtr widget;
    GtkWidget* emptyLabel = nullptr;
    GtkWidget* scroller = nullptr;
    GtkListView* list = nullptr;
    GtkWidget* notShownLabel = nullptr;
    xoj::util::GObjectSPtr<GListStore> store;
    xoj::util::GObjectSPtr<GtkSingleSelection> selection;
    gulong selectionHandler = 0;
    std::string pressedRow;  ///< The id of the row on which the button went down
    /// A key which is down: when it last said so, on which row, and after how many changes of the rows
    struct Held {
        gint64 at = 0;
        std::string row;
        size_t changes = 0;
    };
    std::unordered_map<guint, Held> held;
    size_t changes = 0;  ///< How often the widgets were made to show other contents
    xoj::util::GSourceURef pendingUpdate;
    xoj::util::AliveFlag aliveFlag;
};

}  // namespace xoj::gui
