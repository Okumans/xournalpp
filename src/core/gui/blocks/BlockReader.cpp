/*
 * Xournal++
 *
 * Reads the blocks of a panel
 *
 * @license GNU GPLv2 or later
 */

#include "BlockReader.h"

#include <algorithm>  // for find_if
#include <utility>    // for move

#include "gui/form/Field.h"          // for FormError, Field
#include "util/PlaceholderString.h"  // for PlaceholderString
#include "util/i18n.h"               // for _F, FS

#include "Kinds.h"  // for makeFieldBlock

namespace xoj::blocks {
namespace {

using form::FormError;

std::vector<const char*> kindNames() {
    std::vector<const char*> names;
    for (const BlockKind& kind: blockKinds()) {
        names.push_back(kind.name);
    }
    return names;
}

/// An error which says the place already
class Placed: public FormError {
public:
    using FormError::FormError;
};

bool isOwnId(const std::string& id) {
    return !id.empty() && std::all_of(id.begin(), id.end(),
                                      [](char c) { return g_ascii_isalnum(c) || c == '-' || c == '_' || c == '.'; });
}

/// A text in place of a block: the setting of this name
std::shared_ptr<const Block> readSetting(BlockSource& source, BlockReader::Totals& totals, const std::string& name,
                                         std::string& where, bool inRow) {
    where += " (\"" + BlockReader::shortened(name) + "\")";
    auto part = source.takeSetting(name);
    if (!part) {
        BlockReader::fail("there is no setting with this name: add it with xoj.settings.add");
    }
    if (!totals.ids.insert(name).second) {
        BlockReader::fail("there is another block with this id");
    }
    ++totals.blocks;
    const std::string kind = part->spec.field->getKindName();
    std::shared_ptr<Block> block = makeFieldBlock(std::move(*part), true);
    block->kind = kind;
    block->id = name;
    block->hasOwnId = true;
    return block;
}

/// @param place such as "3, 2"
std::shared_ptr<const Block> readBlock(BlockSource& source, BlockReader::Totals& totals, const std::string& parentId,
                                       size_t index, const std::string& place, int depth, bool inRow) {
    std::string where = "block " + place;
    try {
        if (const auto name = source.settingName()) {
            return readSetting(source, totals, *name, where, inRow);
        }
        const auto kindName = source.takeString("kind");
        if (!kindName) {
            BlockReader::fail("needs a \"kind\": use " + BlockReader::listOf(kindNames()));
        }
        const auto kinds = blockKinds();
        const auto kind =
                std::find_if(kinds.begin(), kinds.end(), [&](const BlockKind& k) { return *kindName == k.name; });
        if (kind == kinds.end()) {
            BlockReader::fail("unknown kind \"" + BlockReader::shortened(*kindName) + "\": use " +
                              BlockReader::listOf(kindNames()));
        }
        const auto given = source.takeId();
        // With a "/", which no id of an author has
        std::string id = given ? *given : parentId + "/" + std::to_string(index);
        if (given) {
            if (!isOwnId(*given)) {
                BlockReader::fail("the id \"" + BlockReader::shortened(*given) +
                                  "\" has other characters than letters, digits, \"-\", \"_\" and \".\"");
            }
            where += " (\"" + BlockReader::shortened(*given) + "\")";
            if (!totals.ids.insert(*given).second) {
                BlockReader::fail("there is another block with this id");
            }
        }
        ++totals.blocks;
        BlockReader reader(source, totals, id, place, depth, inRow, given.has_value(), *kindName);
        std::shared_ptr<Block> block = kind->read(reader);
        if (const auto unknown = source.unknownOption()) {
            BlockReader::fail("a " + *kindName + " has no option \"" + BlockReader::shortened(*unknown) + "\"");
        }
        if (reader.getMissing()) {
            BlockReader::fail(*reader.getMissing());
        }
        block->kind = *kindName;
        block->id = std::move(id);
        block->hasOwnId = given.has_value();
        if (inRow && !block->traits().fitsInRow) {
            BlockReader::fail("a " + *kindName + " cannot be in a row");
        }
        return block;
    } catch (const Placed&) {
        throw;
    } catch (const FormError& e) {
        throw Placed(where + ": " + e.what());
    }
}

}  // namespace

void BlockReader::fail(const std::string& problem) { throw FormError(problem); }

std::string BlockReader::listOf(const std::vector<const char*>& names) {
    std::string all;
    for (size_t i = 0; i < names.size(); ++i) {
        all += i == 0 ? "" : i + 1 == names.size() ? " or " : ", ";
        all += names[i];
    }
    return all;
}

std::string BlockReader::shortened(const std::string& given) {
    constexpr glong MOST = 40;
    // Also zero bytes, which would end the message
    const std::unique_ptr<char, decltype(&g_free)> valid(
            g_utf8_make_valid(given.data(), static_cast<gssize>(given.size())), g_free);
    if (g_utf8_strlen(valid.get(), -1) <= MOST) {
        return valid.get();
    }
    return std::string(valid.get(), g_utf8_offset_to_pointer(valid.get(), MOST)) + "…";
}

void BlockReader::checkDepth() const {
    if (depth > MAX_DEPTH) {
        fail("rows and columns stand in each other at most " + std::to_string(MAX_DEPTH) + " deep");
    }
}

void BlockReader::require(bool given, const std::string& problem) {
    if (!given && !missing) {
        missing = problem;
    }
}

Blocks BlockReader::takeChildren(bool row, size_t most, const char* tooMany) {
    const size_t count = source.countChildren();
    if (count > most) {
        fail(tooMany);
    }
    Blocks blocks;
    for (size_t i = 0; i < count; ++i) {
        if (totals.blocks >= MAX_BLOCKS) {
            totals.notShown += count - i;
            break;
        }
        const std::string where = (place.empty() ? "" : place + ", ") + std::to_string(i + 1);
        std::unique_ptr<BlockSource> child;
        try {
            child = source.child(i);
        } catch (const FormError& e) {
            throw Placed("block " + where + ": " + e.what());
        }
        blocks.push_back(readBlock(*child, totals, id, i, where, depth + 1, inRow || row));
    }
    return blocks;
}

std::shared_ptr<const Block> readContent(BlockSource& source) {
    BlockReader::Totals totals;
    BlockReader reader(source, totals, "", "", 0, false);
    BoxLook look;
    look.padding = MD;
    look.isContent = true;
    readBoxLook(reader, look);
    Blocks blocks = reader.takeChildren(false);
    if (const auto unknown = source.unknownOption()) {
        BlockReader::fail("the content has no option \"" + BlockReader::shortened(*unknown) + "\"");
    }
    if (totals.notShown > 0) {
        blocks.push_back(makeNote("/more", FS(_F("{1} more are not shown") % totals.notShown)));
    }
    return makeColumn("", std::move(blocks), look);
}

}  // namespace xoj::blocks
