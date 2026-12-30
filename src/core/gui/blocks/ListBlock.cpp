/*
 * Xournal++
 *
 * The block "list": rows as those of a RowList
 *
 * @license GNU GPLv2 or later
 */

#include <utility>  // for move

#include "gui/widgets/RowList.h"  // for RowList, RowListSpec

#include "Containers.h"  // for makeList, ListSpec, ListState

namespace xoj::blocks {
namespace {

class ListWidget final: public BlockWidget {
public:
    ListWidget(BlockHost& host, const std::shared_ptr<ListState>& state, const std::string& name,
               const std::string& empty) {
        xoj::gui::RowListSpec spec;
        spec.name = name;
        spec.empty = empty;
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
    }
    GtkWidget* widget() const override { return list->getWidget(); }
    void update(const Block&) override {}
    bool takesKeyboard() const override { return true; }

private:
    std::unique_ptr<xoj::gui::RowList> list;
};

class List final: public Block {
public:
    explicit List(ListSpec spec): spec(std::move(spec)) {}
    std::unique_ptr<BlockWidget> makeWidget(BlockHost& host, const std::shared_ptr<BlockState>& state) const override {
        return std::make_unique<ListWidget>(host, std::static_pointer_cast<ListState>(state), spec.name, spec.empty);
    }
    std::shared_ptr<BlockState> makeState() const override { return std::make_shared<ListState>(); }
    void updateState(BlockState& state) const override {
        auto& list = static_cast<ListState&>(state);
        list.actions = spec.actions;  // First: who hears of the rows may ask
        list.rows->setRows(spec.rows, spec.notShown);
    }

private:
    const ListSpec spec;
};

}  // namespace

std::shared_ptr<const Block> makeList(std::string id, ListSpec spec) {
    auto list = std::make_shared<List>(std::move(spec));
    list->kind = "list";
    list->id = std::move(id);
    return list;
}

}  // namespace xoj::blocks
