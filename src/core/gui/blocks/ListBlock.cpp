/*
 * Xournal++
 *
 * The block "list": rows as those of a RowList
 *
 * @license GNU GPLv2 or later
 */

#include <utility>  // for move

#include "gui/widgets/RowList.h"  // for RowList, RowListSpec
#include "util/i18n.h"            // for _

#include "BlockReader.h"  // for BlockReader
#include "Containers.h"   // for makeList, ListSpec, ListState
#include "Kinds.h"        // for LIST_BLOCK

namespace xoj::blocks {
namespace {

constexpr size_t MAX_LABEL = 200;
constexpr size_t MAX_EMPTY = 1000;

/// A list which is not the whole tab brings no margins of one, is as high as its rows, and shows them in full
void makePlain(GtkWidget* list) {
    gtk_widget_add_css_class(list, "blocks-list");
    for (GtkWidget* c = gtk_widget_get_first_child(list); c; c = gtk_widget_get_next_sibling(c)) {
        gtk_widget_set_vexpand(c, false);
        if (GTK_IS_SCROLLED_WINDOW(c)) {
            gtk_widget_remove_css_class(c, "sidebar-scroller");
            gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(c), true);
        }
    }
}

class ListWidget final: public BlockWidget {
public:
    ListWidget(BlockHost& host, const std::shared_ptr<ListState>& state, const ListSpec& list_) {
        xoj::gui::RowListSpec spec;
        spec.name = list_.name;
        spec.empty = list_.empty;
        spec.wraps = !list_.asTab;
        const std::weak_ptr<ListState> weak = state;
        spec.run = [weak](const std::string& row) {
            const auto now = weak.lock();
            if (const auto actions = now ? now->actions : nullptr) {  // Held: it may set other rows
                actions->run(row);
            }
        };
        spec.toggle = [weak](const std::string& row, bool on) {
            const auto now = weak.lock();
            if (const auto actions = now ? now->actions : nullptr) {
                actions->toggle(row, on);
            }
        };
        spec.leave = [&host]() { host.leave(); };
        spec.lost = [&host]() { host.lostKeyboard(); };
        list = std::make_unique<xoj::gui::RowList>(state->rows, std::move(spec));
        if (!list_.asTab) {
            makePlain(list->getWidget());
        }
    }
    GtkWidget* widget() const override { return list->getWidget(); }
    void update(const Block& now) override;
    bool takesKeyboard() const override { return true; }

private:
    std::unique_ptr<xoj::gui::RowList> list;
};

class List final: public Block {
public:
    explicit List(ListSpec spec): spec(std::move(spec)) {}
    std::unique_ptr<BlockWidget> makeWidget(BlockHost& host, const std::string&,
                                            const std::shared_ptr<BlockState>& state) const override {
        return std::make_unique<ListWidget>(host, std::static_pointer_cast<ListState>(state), spec);
    }
    Traits traits() const override {
        Traits traits;
        traits.shrinks = traits.wantsWidth = traits.fillsWidth = true;
        traits.growsDown = spec.asTab;
        traits.fitsInRow = false;
        return traits;
    }
    std::shared_ptr<BlockState> makeState() const override { return std::make_shared<ListState>(); }
    void updateState(BlockState& state) const override {
        auto& list = static_cast<ListState&>(state);
        list.actions = spec.actions;  // First: who hears of the rows may ask
        list.rows->setRows(spec.rows, spec.notShown);
    }

    const ListSpec spec;
};

/// The rows come by the state; what else the block says, by this
void ListWidget::update(const Block& now) {
    const ListSpec& spec = static_cast<const List&>(now).spec;
    list->setTexts(spec.name, spec.empty);
}

std::shared_ptr<Block> readList(BlockReader& reader) {
    reader.require(reader.id.find('/') == std::string::npos, "a list needs an \"id\"");
    ListSpec list;
    list.name = reader.source.takeText("label", MAX_LABEL, false).value_or("");
    list.empty = reader.source.takeText("empty", MAX_EMPTY, false).value_or(_("Nothing here"));
    reader.source.takeRows(list, reader.totals.rows);
    reader.totals.rows -= list.rows.size();
    return makeList(reader.id, std::move(list));
}

}  // namespace

const BlockKind LIST_BLOCK = {"list", readList};

std::shared_ptr<Block> makeList(std::string id, ListSpec spec) {
    auto list = std::make_shared<List>(std::move(spec));
    list->kind = "list";
    list->id = std::move(id);
    return list;
}

}  // namespace xoj::blocks
