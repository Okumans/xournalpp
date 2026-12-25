#include <algorithm>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "control/ToolEnums.h"
#include "enums/Action.enum.h"
#include "gui/ShortcutSheet.h"
#include "gui/inputdevices/BareKeyShortcuts.h"

namespace {
GVariant* toolTarget(ToolType tool) { return g_variant_new_uint64(tool); }
}  // namespace

TEST(KeyRegistry, everyBareKeyTriggersAKnownAction) {
    const auto bindings = xoj::keys::bareKeyBindings();
    ASSERT_FALSE(bindings.empty());
    for (const auto& b: bindings) {
        SCOPED_TRACE(b.keyLabel);
        ASSERT_NE(b.action, nullptr);
        const std::string_view action = b.action;
        ASSERT_TRUE(action.starts_with("win.")) << action;
        EXPECT_TRUE(Action_fromString(action.substr(4)).has_value()) << action;
        if (action == "win.select-tool") {
            EXPECT_GE(b.target, 0);
            EXPECT_LT(b.target, static_cast<gint64>(TOOL_END_ENTRY));
        } else {
            EXPECT_EQ(b.target, -1);
        }
        EXPECT_NE(std::string_view(b.keyLabel), "");
        EXPECT_NE(std::string_view(b.description), "");
        EXPECT_NE(std::string_view(b.group), "");
    }
}

TEST(KeyRegistry, bareKeyLabelsAreUnique) {
    std::set<std::string> labels;
    for (const auto& b: xoj::keys::bareKeyBindings()) {
        EXPECT_TRUE(labels.insert(b.keyLabel).second) << b.keyLabel;
    }
}

TEST(KeyRegistry, sheetRowsAreTheRegistryEntries) {
    // No application and no menu: the sheet is the bare keys, the keys without an action and the text editor's.
    const auto bindings = xoj::keys::bareKeyBindings();
    std::vector<std::string> expected;
    for (const auto& b: bindings) {
        std::string caps;
        for (const auto& cap: xoj::keys::keyCaps(b.keyLabel)) {
            caps += (caps.empty() ? "" : " ") + cap;
        }
        expected.push_back(caps + "|" + b.description + "|" + b.group);
    }
    expected.push_back("Esc|Close popover, finish editing, clear selection, else default tool|Window");
    for (const char* row:
         {"Ctrl B|Bold", "Ctrl I|Italic", "Ctrl U|Underline", "Ctrl Shift X|Strikethrough", "Ctrl .|Superscript",
          "Ctrl ,|Subscript", "Ctrl Shift H|Highlight", "Ctrl Shift K|Add or change a link", "Ctrl +|Larger font",
          "Ctrl -|Smaller font", "Ctrl A|Select all", "Ctrl Backspace|Delete the word before the cursor",
          "Ctrl Delete|Delete the word after the cursor", "Ctrl Shift Backspace|Delete to the start of the paragraph",
          "Ctrl Shift Delete|Delete to the end of the paragraph"}) {
        expected.push_back(std::string(row) + "|Text editing");
    }

    std::vector<std::string> shown;
    for (const auto& group: collectShortcutGroups(nullptr, nullptr)) {
        for (const auto& row: group.rows) {
            std::string caps;
            for (const auto& cap: row.keys) {
                caps += (caps.empty() ? "" : " ") + cap;
            }
            shown.push_back(caps + "|" + row.description + "|" + group.title);
        }
    }
    std::sort(expected.begin(), expected.end());
    std::sort(shown.begin(), shown.end());
    EXPECT_EQ(shown, expected);
}

TEST(KeyRegistry, sheetEntriesListEveryBareKeyInOrder) {
    std::vector<std::string> fromSheet;
    for (const auto& e: xoj::keys::sheetEntries()) {
        if (e.bareKey) {
            fromSheet.push_back(e.keyLabel);
        }
    }
    std::vector<std::string> fromBindings;
    for (const auto& b: xoj::keys::bareKeyBindings()) {
        fromBindings.push_back(b.keyLabel);
    }
    EXPECT_EQ(fromSheet, fromBindings);
}

TEST(KeyRegistry, sheetOwnsTheWindowAccelerators) {
    EXPECT_TRUE(xoj::keys::isSheetAction("win.command-palette"));
    EXPECT_TRUE(xoj::keys::isSheetAction("win.show-shortcuts"));
    EXPECT_FALSE(xoj::keys::isSheetAction("win.select-tool"));
    EXPECT_FALSE(xoj::keys::isSheetAction("win.save"));
}

TEST(KeyRegistry, paletteHintFindsTheKeyOfAToolCommand) {
    GVariant* pen = g_variant_ref_sink(toolTarget(TOOL_PEN));
    GVariant* eraser = g_variant_ref_sink(toolTarget(TOOL_ERASER));
    GVariant* selectRect = g_variant_ref_sink(toolTarget(TOOL_SELECT_RECT));
    EXPECT_EQ(xoj::keys::bareKeyFor("win.select-tool", pen), std::optional<std::string>("P"));
    EXPECT_EQ(xoj::keys::bareKeyFor("win.select-tool", eraser), std::optional<std::string>("E"));
    // A tool without bare key, a missing target and another action stay unhinted.
    EXPECT_FALSE(xoj::keys::bareKeyFor("win.select-tool", selectRect));
    EXPECT_FALSE(xoj::keys::bareKeyFor("win.select-tool", nullptr));
    EXPECT_FALSE(xoj::keys::bareKeyFor("win.save", nullptr));
    EXPECT_FALSE(xoj::keys::bareKeyFor("win.tool-color", nullptr));
    // The target must have the type of the menu items' targets.
    GVariant* wrongType = g_variant_ref_sink(g_variant_new_int32(TOOL_PEN));
    EXPECT_FALSE(xoj::keys::bareKeyFor("win.select-tool", wrongType));

    // I is Text and Shift+I is Image; T is a hint-less alias of I.
    GVariant* text = g_variant_ref_sink(toolTarget(TOOL_TEXT));
    GVariant* image = g_variant_ref_sink(toolTarget(TOOL_IMAGE));
    GVariant* smart = g_variant_ref_sink(toolTarget(TOOL_SMART_SELECT));
    EXPECT_EQ(xoj::keys::bareKeyFor("win.select-tool", text), std::optional<std::string>("I"));
    EXPECT_EQ(xoj::keys::bareKeyFor("win.select-tool", image), std::optional<std::string>("Shift+I"));
    EXPECT_EQ(xoj::keys::bareKeyFor("win.select-tool", smart), std::optional<std::string>("V"));
    g_variant_unref(text);
    g_variant_unref(image);
    g_variant_unref(smart);
    EXPECT_EQ(xoj::keys::bareKeyFor("win.goto-next", nullptr), std::optional<std::string>("Shift+J"));
    EXPECT_EQ(xoj::keys::bareKeyFor("win.goto-previous", nullptr), std::optional<std::string>("Shift+K"));
    EXPECT_EQ(xoj::keys::bareKeyFor("win.goto-page", nullptr), std::optional<std::string>(":"));
    EXPECT_EQ(xoj::keys::bareKeyFor("win.undo", nullptr), std::optional<std::string>("U"));
    EXPECT_EQ(xoj::keys::bareKeyFor("win.search", nullptr), std::optional<std::string>("/"));

    EXPECT_EQ(xoj::keys::bareKeyFor("win.tool-draw-rectangle", nullptr), std::optional<std::string>("R"));
    EXPECT_EQ(xoj::keys::bareKeyFor("win.show-shortcuts", nullptr), std::optional<std::string>("?"));
    g_variant_unref(pen);
    g_variant_unref(eraser);
    g_variant_unref(selectRect);
    g_variant_unref(wrongType);
}

TEST(KeyRegistry, everyPaletteHintComesFromABareKeyEntry) {
    // A hint is a key of the table and each key of the table that has a hint names a single command.
    std::set<std::string> labels;
    for (const auto& b: xoj::keys::bareKeyBindings()) {
        labels.insert(b.keyLabel);
        if (b.target >= 0) {
            GVariant* target = g_variant_ref_sink(g_variant_new_uint64(static_cast<guint64>(b.target)));
            // T is an alias of I without a palette hint of its own.
            const auto hint = xoj::keys::bareKeyFor(b.action, target);
            EXPECT_EQ(hint, std::string_view(b.keyLabel) == "T" ? std::optional<std::string>("I") :
                                                                  std::optional<std::string>(b.keyLabel));
            g_variant_unref(target);
        }
    }
    EXPECT_TRUE(labels.contains("P"));
}

TEST(KeyRegistry, listsTheBuiltInToolShortcutKeys) {
    std::set<std::string> labels;
    for (const auto& b: xoj::keys::bareKeyBindings()) {
        labels.insert(b.keyLabel);
    }
    for (const char* key: {"I", "T", "Shift+I", "V", "P", "E", "H", "L", "Shift+J", "Shift+K", ":", "U", "/"}) {
        EXPECT_TRUE(labels.contains(key)) << key;
    }
}

TEST(KeyRegistry, keyLabelsSplitIntoOneCapPerKey) {
    using V = std::vector<std::string>;
    EXPECT_EQ(xoj::keys::keyCaps("Shift+I"), (V{"Shift", "I"}));
    EXPECT_EQ(xoj::keys::keyCaps("P"), (V{"P"}));
    EXPECT_EQ(xoj::keys::keyCaps("+"), (V{"+"}));
    EXPECT_EQ(xoj::keys::keyCaps("[ ]"), (V{"[ ]"}));
    EXPECT_EQ(xoj::keys::keyCaps("Ctrl++"), (V{"Ctrl", "+"}));
}
