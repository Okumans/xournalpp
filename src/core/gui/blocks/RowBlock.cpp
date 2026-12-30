/*
 * Xournal++
 *
 * The block "row": blocks side by side, and on further lines what does not fit
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>  // for all_of
#include <utility>    // for move

#include "util/raii/GObjectSPtr.h"  // for WidgetSPtr

#include "BlockReader.h"  // for BlockReader
#include "Containers.h"   // for readBoxLook
#include "Kinds.h"        // for ROW_BLOCK
#include "Layout.h"       // for RowLayout, BoxLook

namespace xoj::blocks {
namespace {

constexpr size_t MAX_IN_ROW = 8;

class RowWidget final: public BlockWidget {
public:
    explicit RowWidget(BlockHost& host):
            box(gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0), xoj::util::adopt), layout(new RowLayout()) {
        layout->setHost(&host);
        BoxLayout::attach(box.get(), layout);
    }
    GtkWidget* widget() const override { return box.get(); }
    void update(const Block& now) override;
    GtkBox* childBox() override { return GTK_BOX(box.get()); }
    /// The row places its blocks itself; a text inside of them is aligned as the row says
    Align childAlign() const override { return align; }

private:
    xoj::util::WidgetSPtr box;
    RowLayout* layout;  ///< The box owns it
    Align align = Align::FILL;
    const char* background = nullptr;
};

class Row final: public Block {
public:
    Row(Blocks content, BoxLook look): content(std::move(content)), look(look) {}
    std::unique_ptr<BlockWidget> makeWidget(BlockHost& host, const std::string&,
                                            const std::shared_ptr<BlockState>&) const override {
        return std::make_unique<RowWidget>(host);
    }
    std::span<const std::shared_ptr<const Block>> children() const override { return content; }
    Traits traits() const override {
        Traits traits;
        traits.wantsWidth = traits.fillsWidth = true;
        // A row of buttons is as one of them
        traits.isAction = !content.empty() && std::all_of(content.begin(), content.end(),
                                                          [](const auto& child) { return child->traits().isAction; });
        traits.stepsAbove = traits.isAction ? 1 : 0;
        return traits;
    }

    const Blocks content;
    const BoxLook look;
};

void RowWidget::update(const Block& now) {
    const auto& row = static_cast<const Row&>(now);
    std::vector<Traits> traits;
    for (const auto& child: row.content) {
        traits.push_back(child->traits());
    }
    align = row.look.align;
    showBackground(box.get(), background, row.look.background);
    layout->set(row.look, std::move(traits));
    gtk_widget_queue_resize(box.get());
}

std::shared_ptr<Block> readRow(BlockReader& reader) {
    reader.checkDepth();
    BoxLook look;
    look.gap = SM;
    readBackground(reader, look);
    readBoxLook(reader, look);
    static const std::string TOO_MANY = "a row has at most " + std::to_string(MAX_IN_ROW) + " blocks";
    return std::make_shared<Row>(reader.takeChildren(true, MAX_IN_ROW, TOO_MANY.c_str()), look);
}

}  // namespace

const BlockKind ROW_BLOCK = {"row", readRow};

}  // namespace xoj::blocks
