/*
 * Xournal++
 *
 * The block "column", and what rows and columns have in common
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>  // for any_of
#include <iterator>   // for begin, end
#include <utility>    // for move

#include "util/raii/GObjectSPtr.h"  // for WidgetSPtr

#include "BlockReader.h"  // for BlockReader
#include "Containers.h"   // for makeColumn, readBoxLook
#include "Kinds.h"        // for COLUMN_BLOCK
#include "Layout.h"       // for ColumnLayout, BoxLook, STEPS

namespace xoj::blocks {
namespace {

struct AlignName {
    const char* name;
    Align align;
};
constexpr AlignName ALIGNS[] = {
        {"start", Align::START}, {"center", Align::CENTER}, {"end", Align::END}, {"fill", Align::FILL}};

class ColumnWidget final: public BlockWidget {
public:
    ColumnWidget(BlockHost& host, bool grows):
            box(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), xoj::util::adopt), layout(new ColumnLayout()) {
        layout->setHost(&host);
        BoxLayout::attach(box.get(), layout);
        gtk_widget_set_vexpand(box.get(), true);
        if (grows) {
            outer = xoj::util::WidgetSPtr(gtk_scrolled_window_new(), xoj::util::adopt);
            auto* scroller = GTK_SCROLLED_WINDOW(outer.get());
            gtk_scrolled_window_set_policy(scroller, GTK_POLICY_EXTERNAL, GTK_POLICY_AUTOMATIC);
            gtk_scrolled_window_set_propagate_natural_height(scroller, true);
            gtk_scrolled_window_set_child(scroller, box.get());
            gtk_widget_add_css_class(outer.get(), "blocks-scroller");
        }
    }
    GtkWidget* widget() const override { return outer ? outer.get() : box.get(); }
    bool fits(const Block& now) const override;
    void update(const Block& now) override;
    GtkBox* childBox() override { return GTK_BOX(box.get()); }
    Align childAlign() const override { return align; }

private:
    xoj::util::WidgetSPtr box;
    xoj::util::WidgetSPtr outer;  ///< Which scrolls, if it grows
    ColumnLayout* layout;         ///< The box owns it
    Align align = Align::FILL;
};

class Column final: public Block {
public:
    Column(Blocks content, BoxLook look, bool grows): content(std::move(content)), look(look), grows(grows) {}
    std::unique_ptr<BlockWidget> makeWidget(BlockHost& host, const std::string&,
                                            const std::shared_ptr<BlockState>&) const override {
        return std::make_unique<ColumnWidget>(host, grows);
    }
    std::span<const std::shared_ptr<const Block>> children() const override { return content; }
    bool hasEdges() const override { return look.isContent && look.padding != NONE_STEP; }
    Traits traits() const override {
        Traits traits;
        traits.wantsWidth = traits.fillsWidth = true;
        traits.growsDown = grows;
        // What can be lower than it is stays so inside of a column: else a long list is higher than the panel
        traits.shrinks = grows || std::any_of(content.begin(), content.end(),
                                              [](const auto& child) { return child->traits().shrinks; });
        return traits;
    }

    const Blocks content;
    const BoxLook look;
    const bool grows;
};

bool ColumnWidget::fits(const Block& now) const { return static_cast<const Column&>(now).grows == bool(outer); }

void ColumnWidget::update(const Block& now) {
    const auto& column = static_cast<const Column&>(now);
    std::vector<Traits> traits;
    for (const auto& child: column.content) {
        traits.push_back(child->traits());
    }
    align = column.look.align;
    layout->set(column.look, std::move(traits));
    gtk_widget_queue_resize(box.get());
}

std::shared_ptr<Block> readColumn(BlockReader& reader) {
    reader.checkDepth();
    BoxLook look;
    readBoxLook(reader, look);
    const bool grows = reader.source.takeBool("grow").value_or(false);
    return makeColumn(reader.id, reader.takeChildren(false), look, grows);
}

}  // namespace

const BlockKind COLUMN_BLOCK = {"column", readColumn};

std::shared_ptr<Block> makeColumn(std::string id, Blocks children, BoxLook look, bool grows) {
    auto column = std::make_shared<Column>(std::move(children), look, grows);
    column->kind = "column";
    column->id = std::move(id);
    return column;
}

void readBoxLook(BlockReader& reader, BoxLook& look) {
    if (const Step* step = reader.takeName("gap", STEPS)) {
        look.gap = static_cast<int>(step - STEPS);
    }
    if (const Step* step = reader.takeName("padding", STEPS)) {
        look.padding = static_cast<int>(step - STEPS);
    }
    if (const AlignName* align = reader.takeName("align", ALIGNS)) {
        look.align = align->align;
    }
}

}  // namespace xoj::blocks
