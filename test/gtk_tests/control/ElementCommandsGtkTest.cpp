/*
 * Xournal++
 *
 * With one element of each kind selected: which commands of the menu apply, and what the color of the palette, of a
 * script and of the bar for marks in a PDF does. (The other commands: ElementStyleTableTest in the unit tests.)
 *
 * XOJ_PRINT_TABLE=1 prints the cells as they come out.
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"

#ifdef ENABLE_PLUGINS

#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../plugin/LuaApiFixture.h"
#include "control/ToolHandler.h"
#include "control/UndoRedoController.h"
#include "control/toolstyle/StyleController.h"
#include "gui/PdfFloatingToolbox.h"

#include "KindElements.h"

namespace {

using namespace xoj::test;
using Names = std::vector<std::string>;

struct Cell {
    const char* selection;
    const char* command;
    const char* expected;
};

class ElementCommandsGtk: public LuaApiTest {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        LuaApiTest::SetUp();
    }
    void TearDown() override {
        if (control) {
            LuaApiTest::TearDown();
        }
    }

    /// Only these elements are on the page, and selected
    void begin(const Names& wanted) {
        control->clearSelection();
        control->getUndoRedoHandler()->clearContents();
        names = wanted;
        elements.clear();
        edit([&](const DocumentWrite& write) {
            Layer* layer = page->getSelectedLayer();
            layer->clearNoFree(write);
            for (const auto& name: names) {
                auto e = makeElement(name);
                elements.push_back(e.get());
                layer->addElement(write, std::move(e));
            }
        });
        page->firePageChanged();
        choose(TOOL_SELECT_RECT);
        InsertionOrderRef refs;
        for (const Element* e: elements) {
            refs.emplace_back(e, page->getSelectedLayer()->indexOf(e));
        }
        auto selection = SelectionFactory::createFromElementsOnActiveLayer(control.get(), page, view, std::move(refs));
        xournal->setSelection(selection.release());
        pump();
    }

    Values values() const {
        Values v;
        for (size_t i = 0; i < names.size(); ++i) {
            describe(*elements[i], names[i], v);
        }
        return v;
    }

    std::string enabledCommands() {
        std::string out;
        const auto* db = control->getActionDatabase();
        for (const auto& [name, action]: {std::pair{"color", Action::TOOL_COLOR},
                                          {"size", Action::TOOL_SIZE},
                                          {"fill", Action::TOOL_FILL},
                                          {"line", Action::TOOL_PEN_LINE_STYLE}}) {
            out += db->isActionEnabled(action) ? std::string(" ") + name : "";
        }
        control->getStyleController().toolLineStyleChanged();
        ActionRef ref = control->getActionDatabase()->getAction(Action::TOOL_PEN_LINE_STYLE);
        GVariant* state = g_action_get_state(G_ACTION(ref.get()));
        out += std::string(" (line style ") + g_variant_get_string(state, nullptr) + ")";
        g_variant_unref(state);
        return out;
    }

    Names names;
    std::vector<const Element*> elements;
};

}  // namespace

TEST_F(ElementCommandsGtk, eachCommandWithEachKindSelected) {
    const std::vector<Names> selections = {{"pen"},
                                           {"filled"},
                                           {"marker"},
                                           {"whiteout"},
                                           {"box"},
                                           {"arrow"},
                                           {"text"},
                                           {"link"},
                                           {"pen", "filled"},
                                           {"marker", "whiteout"},
                                           {"text", "marker"},
                                           {"filled", "marker", "whiteout", "box", "text", "link"}};
    const std::map<std::string, std::function<void()>> commands = {
            {"palette",
             [this] {
                 control->getActionDatabase()->fireChangeActionState(Action::TOOL_COLOR, uint32_t{0xff00aa11U});
             }},
            // (An error if no element of the selection can have it: nothing changes then)
            {"script", [this] { run("pcall(app.changeToolColor, { color = 0x00aa11, selection = true })"); }},
            {"PDF bar",
             [this] {
                 auto* bar = window->getPdfToolbox();
                 bar->showForObjectSelection(100, 100);
                 if (!bar->isHidden()) {
                     g_signal_emit_by_name(window->get("pdfTbPresetBlue"), "clicked");
                 }
             }},
    };
    std::vector<Cell> table = {
#include "ElementCommandsTable.inc"
    };
    std::map<std::string, std::string> expected;
    for (const Cell& c: table) {
        expected[std::string(c.selection) + " / " + c.command] = c.expected;
    }
    const auto check = [&expected](const std::string& selection, const std::string& command, const std::string& got) {
        if (std::getenv("XOJ_PRINT_TABLE")) {
            std::printf("CELL    {\"%s\", \"%s\",\nCELL     \"%s\"},\n", selection.c_str(), command.c_str(),
                        got.c_str());
        }
        EXPECT_EQ(got, expected[selection + " / " + command]) << selection << " / " << command;
    };
    for (const Names& selection: selections) {
        std::string column;
        for (const auto& n: selection) {
            column += (column.empty() ? "" : "+") + n;
        }
        begin(selection);
        check(column, "offered", enabledCommands());
        for (const auto& [name, command]: commands) {
            SCOPED_TRACE(column + " / " + name);
            begin(selection);
            const Values before = values();
            command();
            pump();
            const Values after = values();
            std::string got = diff(before, after);
            auto* undoRedo = control->getUndoRedoHandler();
            int steps = 0;
            while (undoRedo->canUndo()) {
                got += " [" + undoRedo->undoDescription() + "]";
                UndoRedoController::undo(control.get());
                ++steps;
            }
            EXPECT_EQ(diff(before, values()), "") << "after undo";
            for (; steps > 0; --steps) {
                UndoRedoController::redo(control.get());
            }
            EXPECT_EQ(diff(after, values()), "") << "after redo";
            check(column, name, got);
        }
    }
    EXPECT_EQ(table.size(), selections.size() * (commands.size() + 1));
}

#endif
