/*
 * Xournal++
 *
 * The block "drawing": an area into which the author draws
 *
 * @license GNU GPLv2 or later
 */

#include <cmath>    // for isfinite
#include <memory>   // for shared_ptr, make_shared
#include <string>   // for string
#include <utility>  // for move

#include "util/raii/GObjectSPtr.h"  // for WidgetSPtr

#include "BlockReader.h"  // for BlockReader
#include "DrawingArea.h"  // for AreaState, newDrawingArea
#include "Kinds.h"        // for DRAWING_BLOCK

namespace xoj::blocks {
namespace {

constexpr size_t MAX_LABEL = 200;

class AreaWidget final: public BlockWidget {
public:
    explicit AreaWidget(std::shared_ptr<AreaState> state):
            area(newDrawingArea(std::move(state)), xoj::util::adopt) {}
    GtkWidget* widget() const override { return area.get(); }
    void update(const Block& now) override;
    void refresh() override { pokeDrawingArea(area.get()); }

private:
    xoj::util::WidgetSPtr area;
};

class Area final: public Block {
public:
    std::string label;
    AreaSize size;
    std::shared_ptr<const AreaPainter> painter;

    std::unique_ptr<BlockWidget> makeWidget(BlockHost&, const std::string&,
                                            const std::shared_ptr<BlockState>& state) const override {
        return std::make_unique<AreaWidget>(std::static_pointer_cast<AreaState>(state));
    }
    std::shared_ptr<BlockState> makeState() const override { return std::make_shared<AreaState>(); }
    void updateState(BlockState& state) const override {
        auto& area = static_cast<AreaState&>(state);
        area.painter = painter;
        area.wanted = true;
    }
    Traits traits() const override {
        Traits traits;
        traits.stretches = traits.fillsWidth = true;
        traits.growsDown = !size.height && !size.aspect;
        traits.keepsHeight = !traits.growsDown;
        return traits;
    }
};

void AreaWidget::update(const Block& now) {
    const auto& block = static_cast<const Area&>(now);
    updateDrawingArea(area.get(), block.label, block.size);
}

std::optional<double> takeSize(BlockReader& reader, const char* name, double least, double most, const char* range) {
    const auto given = reader.source.takeNumber(name);
    if (given && !(*given >= least && *given <= most)) {
        BlockReader::fail(std::string("\"") + name + "\" is a number from " + range);
    }
    return given;
}

std::shared_ptr<Block> readArea(BlockReader& reader) {
    auto area = std::make_shared<Area>();
    area->label = reader.source.takeText("label", MAX_LABEL, false).value_or("");
    area->size.height = takeSize(reader, "height", 20, 2000, "20 to 2000");
    area->size.aspect = takeSize(reader, "aspect", 0.1, 10, "0.1 to 10");
    area->painter = reader.source.takePainter("draw");
    if (area->size.height && area->size.aspect) {
        BlockReader::fail("\"height\" or \"aspect\", not both");
    }
    reader.require(reader.hasOwnId, "needs an \"id\"");
    reader.require(!area->label.empty(), "needs a \"label\", which a screen reader says");
    reader.require(area->painter != nullptr, "needs a \"draw\", which is a function");
    return area;
}

}  // namespace

const BlockKind DRAWING_BLOCK = {"drawing", readArea};

}  // namespace xoj::blocks
