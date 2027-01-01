/*
 * Xournal++
 *
 * Reads the blocks of a panel: what every kind has, the limits and the places of errors
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>        // for size_t
#include <iterator>       // for begin, end, size
#include <memory>         // for shared_ptr, unique_ptr
#include <optional>       // for optional
#include <span>           // for span
#include <string>         // for string
#include <string_view>    // for string_view
#include <unordered_set>  // for unordered_set
#include <vector>         // for vector

#include "AreaPainter.h"  // for AreaPainter
#include "Block.h"        // for Block, Blocks, Action
#include "Containers.h"  // for ListSpec
#include "Picture.h"     // for Picture

namespace xoj::blocks {

/**
 * What a script or a dialog says about one block. A script's language is behind it, so that no kind knows one. Each
 * option is taken once: what is left over does not exist.
 *
 * All throw form::FormError if an option is of another type.
 */
class BlockSource {
public:
    virtual ~BlockSource() = default;
    /// A name: of a kind, a step, a size. Nothing but a text
    virtual std::optional<std::string> takeString(std::string_view name) = 0;
    /// A text which is shown, so a number is one too. It is cleaned and cut
    virtual std::optional<std::string> takeText(std::string_view name, size_t maxLetters, bool keepLines) = 0;
    virtual std::optional<bool> takeBool(std::string_view name) = 0;
    virtual std::optional<std::string> takeId() = 0;
    virtual std::shared_ptr<const Action> takeAction(std::string_view name) = 0;
    /// The name of an icon, or the path of an image
    virtual std::optional<std::string> takeIcon(std::string_view name) = 0;
    /// A list of tables of one option, such as the messages of a chat: how many, and each
    virtual std::optional<size_t> countItems(std::string_view) { return std::nullopt; }
    virtual std::unique_ptr<BlockSource> item(std::string_view, size_t) { return nullptr; }
    /// The rows with what stands behind them: "rows", "run" and "toggle"
    virtual void takeRows(ListSpec& list, size_t most) = 0;
    /// The blocks inside: how many, and each
    virtual size_t countChildren() = 0;
    virtual std::unique_ptr<BlockSource> child(size_t index) = 0;
    /// An option which nobody has taken
    virtual std::optional<std::string> unknownOption() const = 0;

    /// A number, also one which is not finite. A source which has no numbers or pictures leaves these
    virtual std::optional<double> takeNumber(std::string_view) { return std::nullopt; }
    virtual std::optional<Picture> takeImage(std::string_view) { return std::nullopt; }
    /// Who draws an area, from the function of this name. A source which runs no code leaves this
    virtual std::shared_ptr<const AreaPainter> takePainter(std::string_view) { return nullptr; }

    // What fields need. A source which has no fields leaves these
    /// All options which are left and are data, for the fields of a form, which read their own
    virtual json::Object takeRest() { return {}; }
    /// The `check` of a field
    virtual std::function<std::string(const json::Value&, const json::Object&)> takeCheck(std::string_view) {
        return {};
    }
    /// Notes the files which the user picks
    virtual std::function<void(const form::PickedFile&)> pickedFiles() { return {}; }
    /// If the block is a text in place of a table: the name of a setting
    virtual std::optional<std::string> settingName() const { return std::nullopt; }
    /// The field of the setting, or nothing if there is none
    virtual std::optional<FieldPart> takeSetting(const std::string&) { return std::nullopt; }
};

class BlockReader;

struct BlockKind {
    const char* name;
    /// Takes the options of its kind. @throw form::FormError
    std::shared_ptr<Block> (*read)(BlockReader& reader);
};
/// The table in which a kind is registered
std::span<const BlockKind> blockKinds();

/// The one who reads one block
class BlockReader {
public:
    static constexpr int MAX_DEPTH = 4;
    static constexpr size_t MAX_BLOCKS = 200;
    static constexpr size_t MAX_ROWS = 10000;

    /// What all blocks of one content share
    struct Totals {
        size_t blocks = 0;
        size_t notShown = 0;
        size_t rows = MAX_ROWS;
        std::unordered_set<std::string> ids;
        std::unordered_set<std::string> keys;  ///< Of buttons
        PictureBudget pictures;
    };

    /// @param place where it stands, such as "3, 2". Empty for the content
    BlockReader(BlockSource& source, Totals& totals, std::string id, std::string place, int depth, bool inRow,
                bool hasOwnId = false, std::string kind = {}):
            kind(std::move(kind)),
            source(source),
            totals(totals),
            id(std::move(id)),
            hasOwnId(hasOwnId),
            place(std::move(place)),
            depth(depth),
            inRow(inRow) {}

    const std::string kind;  ///< Of the block which is read
    BlockSource& source;
    Totals& totals;
    const std::string id;  ///< Of the block which is read
    const bool hasOwnId;   ///< See Block

    /// Said after the check for options which do not exist, which tells more
    void require(bool given, const std::string& problem);
    const std::optional<std::string>& getMissing() const { return missing; }

    /// The entry of the table which has the name the author gave, or nullptr if there is none. @throw form::FormError
    template <class Entry, size_t N>
    const Entry* takeName(const char* option, const Entry (&entries)[N]) {
        const auto wish = source.takeString(option);
        if (!wish) {
            return nullptr;
        }
        std::vector<const char*> names;
        for (const Entry& entry: entries) {
            if (*wish == entry.name) {
                return &entry;
            }
            names.push_back(entry.name);
        }
        fail(std::string(option) + " = \"" + shortened(*wish) + "\": use " + listOf(names));
    }

    /// For what holds other blocks: it may not stand too deep in others of this sort. @throw form::FormError
    void checkDepth() const;

    /**
     * The blocks inside, read
     * @param row whether they stand in a row
     * @param most how many there may be, with what to say if there are more
     * @throw form::FormError
     */
    Blocks takeChildren(bool row, size_t most = SIZE_MAX, const char* tooMany = "");

    /// What a script has written, short enough for a message
    static std::string shortened(const std::string& given);
    [[noreturn]] static void fail(const std::string& problem);
    /// "a, b or c"
    static std::string listOf(const std::vector<const char*>& names);

private:
    const std::string place;
    const int depth;
    const bool inRow;
    std::optional<std::string> missing;
};

/// The column which holds all of the panel, from what is said about it. @throw form::FormError, with the place
std::shared_ptr<const Block> readContent(BlockSource& source);

}  // namespace xoj::blocks
