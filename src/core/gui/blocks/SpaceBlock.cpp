/*
 * Xournal++
 *
 * The block "space": free room
 *
 * @license GNU GPLv2 or later
 */

#include "util/raii/GObjectSPtr.h"  // for WidgetSPtr

#include "Kinds.h"  // for SPACE_BLOCK

namespace xoj::blocks {
namespace {

class SpaceWidget final: public BlockWidget {
public:
    SpaceWidget(): box(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), xoj::util::adopt) {}
    GtkWidget* widget() const override { return box.get(); }
    void update(const Block&) override {}

private:
    xoj::util::WidgetSPtr box;
};

class Space final: public Block {
public:
    std::unique_ptr<BlockWidget> makeWidget(BlockHost&, const std::string&,
                                            const std::shared_ptr<BlockState>&) const override {
        return std::make_unique<SpaceWidget>();
    }
    Traits traits() const override {
        Traits traits;
        traits.growsDown = traits.stretches = traits.fillsWidth = true;
        return traits;
    }
};

std::shared_ptr<Block> readSpace(BlockReader&) { return std::make_shared<Space>(); }

}  // namespace

const BlockKind SPACE_BLOCK = {"space", readSpace};

}  // namespace xoj::blocks
