/*
 * Xournal++
 *
 * The block "column": blocks from top to bottom
 *
 * @license GNU GPLv2 or later
 */

#include <utility>  // for move

#include "util/raii/GObjectSPtr.h"  // for WidgetSPtr

#include "Containers.h"  // for makeColumn

namespace xoj::blocks {
namespace {

class ColumnWidget final: public BlockWidget {
public:
    ColumnWidget(): box(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), xoj::util::adopt) {
        gtk_widget_set_vexpand(box.get(), true);
    }
    GtkWidget* widget() const override { return box.get(); }
    void update(const Block&) override {}
    GtkBox* childBox() override { return GTK_BOX(box.get()); }

private:
    xoj::util::WidgetSPtr box;
};

class Column final: public Block {
public:
    explicit Column(Blocks content): content(std::move(content)) {}
    std::unique_ptr<BlockWidget> makeWidget(BlockHost&, const std::shared_ptr<BlockState>&) const override {
        return std::make_unique<ColumnWidget>();
    }
    std::span<const std::shared_ptr<const Block>> children() const override { return content; }

private:
    const Blocks content;
};

}  // namespace

std::shared_ptr<const Block> makeColumn(std::string id, Blocks children) {
    auto column = std::make_shared<Column>(std::move(children));
    column->kind = "column";
    column->id = std::move(id);
    return column;
}

}  // namespace xoj::blocks
