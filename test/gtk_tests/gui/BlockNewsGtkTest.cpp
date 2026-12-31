/*
 * Xournal++
 *
 * What a screen reader is to say of the blocks
 *
 * @license GNU GPLv2 or later
 */

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include <gtest/gtest.h>

#include "gui/blocks/Block.h"
#include "gui/blocks/BlockReader.h"

using namespace xoj::blocks;

namespace {

/// Blocks with nothing but texts for options, as an author would write them
class Source final: public BlockSource {
public:
    explicit Source(std::map<std::string, std::string, std::less<>> options, bool isContent = false):
            options(std::move(options)), isContent(isContent) {}
    std::optional<std::string> takeString(std::string_view name) override {
        const auto at = isContent ? options.end() : options.find(name);
        return at == options.end() ? std::nullopt : std::optional(at->second);
    }
    std::optional<std::string> takeText(std::string_view name, size_t, bool) override { return takeString(name); }
    std::optional<bool> takeBool(std::string_view) override { return std::nullopt; }
    std::optional<std::string> takeId() override { return std::nullopt; }
    std::shared_ptr<const Action> takeAction(std::string_view) override { return nullptr; }
    std::optional<std::string> takeIcon(std::string_view) override { return std::nullopt; }
    void takeRows(ListSpec&, size_t) override {}
    size_t countChildren() override { return isContent ? 1 : 0; }
    std::unique_ptr<BlockSource> child(size_t) override { return std::make_unique<Source>(options); }
    std::optional<std::string> unknownOption() const override { return std::nullopt; }

private:
    std::map<std::string, std::string, std::less<>> options;
    const bool isContent;
};

struct Host final: public BlockHost {
    void activate(const std::string&) override {}
    void leave() override {}
    void lostKeyboard() override {}
    int getPanelWidth() const override { return 240; }
    void notePanelWidth(int) override {}
    void userChanged(const std::string&, const xoj::json::Value&, const xoj::form::PickedFile*) override {}
    void recheckFields() override {}
    xoj::json::Object values() const override { return {}; }
};

std::shared_ptr<const Block> label(const std::string& text, const std::string& style) {
    Source source({{"kind", "label"}, {"text", text}, {"style", style}}, true);
    return readContent(source)->children()[0];
}

class BlockNews: public ::testing::Test {
protected:
    static void SetUpTestSuite() { ASSERT_TRUE(gtk_init_check()); }
    BlockNews(): widget(label("first", "dimmed")->makeWidget(host, "label", nullptr)) {}
    void show(const std::string& text, const std::string& style) { widget->update(*label(text, style)); }

    Host host;
    std::unique_ptr<BlockWidget> widget;
};

}  // namespace

TEST_F(BlockNews, anErrorIsSaidOnce) {
    show("No program", "error");
    EXPECT_EQ(widget->takeNews(), "No program");
    EXPECT_EQ(widget->takeNews(), "");
    show("No program", "error");
    EXPECT_EQ(widget->takeNews(), "") << "the same content again";
    show("No answer", "error");
    EXPECT_EQ(widget->takeNews(), "No answer");
    show("No answer", "dimmed");
    show("No answer", "error");
    EXPECT_EQ(widget->takeNews(), "No answer") << "it has come again";
    show("Fine", "success");
    EXPECT_EQ(widget->takeNews(), "");
}

/// The panel is not seen while its content changes: only what is true when it opens is said
TEST_F(BlockNews, anErrorWhichIsGoneIsNotSaid) {
    show("Not connected", "error");
    show("Connected", "success");
    EXPECT_EQ(widget->takeNews(), "");
    show("Not connected", "error");
    show("Still not connected", "error");
    EXPECT_EQ(widget->takeNews(), "Still not connected");
}

TEST_F(BlockNews, anErrorWaitsUntilItIsSaid) {
    show("Not connected", "error");
    show("Not connected", "error");
    EXPECT_EQ(widget->takeNews(), "Not connected");
}
