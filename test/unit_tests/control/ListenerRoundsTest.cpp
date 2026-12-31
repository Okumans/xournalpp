/*
 * Xournal++
 *
 * Every registry which tells listeners something lets them come and go meanwhile
 *
 * @license GNU GPLv2 or later
 */

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <config-test.h>
#include <gtest/gtest.h>

#include "control/Control.h"
#include "control/canvastool/CanvasTool.h"
#include "control/canvastool/CanvasToolRegistry.h"
#include "control/commands/PlaceholderRegistry.h"
#include "control/layer/LayerController.h"
#include "control/layer/LayerCtrlListener.h"
#include "control/zoom/ZoomControl.h"
#include "control/zoom/ZoomListener.h"
#include "gui/GladeSearchpath.h"
#include "model/PageListener.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"
#include "util/Registration.h"

#include "filesystem.h"

using xoj::canvastool::CanvasTool;
using xoj::canvastool::CanvasToolListener;

namespace {

/**
 * Four listeners a to d, of which a to c listen at first. The first time it is told, a leaves, takes c with it and
 * brings d. So the first round tells a and b, the next one b and d.
 */
struct Round {
    std::string told;
    std::function<void(char)> join;
    std::function<void(char)> leave;
    bool changed = false;

    void hear(char who) {
        told += who;
        if (who == 'a' && !std::exchange(changed, true)) {
            leave('a');
            leave('c');
            join('d');
        }
    }

    void check(const std::function<void()>& fire) {
        for (char c: {'a', 'b', 'c'}) {
            join(c);
        }
        fire();
        EXPECT_EQ(told, "ab");
        told.clear();
        fire();
        EXPECT_EQ(told, "bd");
    }
};

struct LayerEar: LayerCtrlListener {
    Round* round = nullptr;
    char name = 0;
    void rebuildLayerMenu() override { round->hear(name); }
    void layerVisibilityChanged() override {}
    void updateSelectedLayer() override {}
};

struct ZoomEar: ZoomListener {
    Round* round = nullptr;
    char name = 0;
    void zoomChanged() override { round->hear(name); }
};

struct PageEar: PageListener {
    Round* round = nullptr;
    char name = 0;
    void pageChanged() override { round->hear(name); }
};

struct UndoEar: UndoRedoListener {
    Round* round = nullptr;
    char name = 0;
    void undoRedoChanged() override { round->hear(name); }
    void undoRedoPageChanged(PageRef) override {}
};

struct PlaceholderEar: PlaceholderListener {
    Round* round = nullptr;
    char name = 0;
    void placeholderAdded(const Placeholder&) override {}
    void placeholderRemoved(const Placeholder&) override {}
    void placeholderChanged(const Placeholder&) override { round->hear(name); }
};

struct ToolEar: CanvasToolListener {
    Round* round = nullptr;
    char name = 0;
    void toolAdded(const CanvasTool&) override { round->hear(name); }
    void toolRemoved(const CanvasTool&) override {}
};

template <class Ear>
struct Ears {
    std::vector<std::unique_ptr<Ear>> all;
    explicit Ears(Round& round) {
        for (char c: {'a', 'b', 'c', 'd'}) {
            all.push_back(std::make_unique<Ear>());
            all.back()->round = &round;
            all.back()->name = c;
        }
    }
    Ear* operator[](char c) { return all[static_cast<size_t>(c - 'a')].get(); }
};

struct NothingUndoAction: UndoAction {
    NothingUndoAction(): UndoAction("NothingUndoAction") {}
    bool takeBack(const DocumentWrite&) override { return true; }
    bool repeat(const DocumentWrite&) override { return true; }
    void tell(Control*) override {}
    std::string getText() override { return "Nothing"; }
};

class ControlFixture {
public:
    ControlFixture() {
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        control = std::make_unique<Control>(nullptr, &paths);
    }
    GladeSearchpath paths;
    std::unique_ptr<Control> control;
};

}  // namespace

TEST(ListenerRoundsTest, layerController) {
    ControlFixture f;
    Round round;
    Ears<LayerEar> ears(round);
    LayerController layers(f.control.get());
    round.join = [&](char c) { ears[c]->registerListener(&layers); };
    round.leave = [&](char c) { ears[c]->unregisterListener(); };
    round.check([&] { layers.fireRebuildLayerMenu(); });
}

TEST(ListenerRoundsTest, zoomControl) {
    struct Zoom: ZoomControl {
        using ZoomControl::fireZoomChanged;
    } zoom;
    Round round;
    Ears<ZoomEar> ears(round);
    round.join = [&](char c) { zoom.addZoomListener(ears[c]); };
    round.leave = [&](char c) { zoom.removeZoomListener(ears[c]); };
    round.check([&] { zoom.fireZoomChanged(); });
}

TEST(ListenerRoundsTest, pageHandler) {
    auto page = std::make_shared<XojPage>(100.0, 100.0);
    Round round;
    Ears<PageEar> ears(round);
    round.join = [&](char c) { ears[c]->registerToHandler(page); };
    round.leave = [&](char c) { ears[c]->unregisterFromHandler(); };
    round.check([&] { page->firePageChanged(); });
}

/// Nothing ever stops listening here, so there are only newcomers. Several, to make the list grow
TEST(ListenerRoundsTest, undoRedoHandler) {
    ControlFixture f;
    UndoRedoHandler undo(*f.control->getDocument(), nullptr);
    std::string told;
    struct Ear: UndoRedoListener {
        std::function<void()> then = [] {};
        void undoRedoChanged() override { then(); }
        void undoRedoPageChanged(PageRef) override {}
    };
    std::vector<std::unique_ptr<Ear>> ears;
    auto join = [&](char name) {
        ears.push_back(std::make_unique<Ear>());
        undo.addUndoRedoListener(ears.back().get());
        ears.back()->then = [&told, name] { told += name; };
    };
    for (char c: {'a', 'b', 'c'}) {
        join(c);
    }
    ears[0]->then = [&, grown = false]() mutable {
        told += 'a';
        if (std::exchange(grown, true)) {
            return;
        }
        for (char c: std::string("defghij")) {
            join(c);
        }
    };
    undo.fireUpdateUndoRedoButtons({});
    EXPECT_EQ(told, "abc");
    told.clear();
    undo.fireUpdateUndoRedoButtons({});
    EXPECT_EQ(told, "abcdefghij");
}

TEST(ListenerRoundsTest, undoRedoHooks) {
    ControlFixture f;
    Round round;
    UndoRedoHandler undo(*f.control->getDocument(), nullptr);
    xoj::util::Registration hooks[4];
    round.join = [&](char c) {
        hooks[c - 'a'] = undo.addPostActionListener([&round, c](const std::vector<PageRef>&) { round.hear(c); });
    };
    round.leave = [&](char c) { hooks[c - 'a'].reset(); };
    round.check([&] { undo.addUndoAction(std::make_unique<NothingUndoAction>()); });
}

TEST(ListenerRoundsTest, placeholderRegistry) {
    PlaceholderRegistry placeholders;
    const auto entry = placeholders.add("test.x", "A value");
    Round round;
    Ears<PlaceholderEar> ears(round);
    xoj::util::Registration listening[4];
    round.join = [&](char c) { listening[c - 'a'] = placeholders.listen(*ears[c]); };
    round.leave = [&](char c) { listening[c - 'a'].reset(); };
    round.check([&] { placeholders.setValue("test.x", "1"); });
}

TEST(ListenerRoundsTest, canvasToolRegistry) {
    struct Tool: CanvasTool {
        explicit Tool(const std::string& id): CanvasTool(id, xoj::tool::getToolSpec(TOOL_NONE)) {}
    };
    xoj::canvastool::CanvasToolRegistry tools;
    Round round;
    Ears<ToolEar> ears(round);
    xoj::util::Registration listening[4];
    round.join = [&](char c) { listening[c - 'a'] = tools.listen(*ears[c]); };
    round.leave = [&](char c) { listening[c - 'a'].reset(); };
    std::vector<xoj::util::Registration> added;
    round.check([&] {
        added.push_back(std::move(*tools.add(std::make_unique<Tool>("test.t" + std::to_string(added.size())))));
    });
}
