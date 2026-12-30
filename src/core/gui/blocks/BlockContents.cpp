/*
 * Xournal++
 *
 * The blocks of a panel, without their widgets
 *
 * @license GNU GPLv2 or later
 */

#include "BlockContents.h"

#include <utility>  // for move

namespace xoj::blocks {

std::string keyOf(const Block& block) { return block.kind + " " + block.id; }

void BlockContents::set(std::shared_ptr<const Block> newContent) {
    auto before = std::move(states);
    states.clear();
    blocks.clear();
    const std::function<void(const Block&)> visit = [&](const Block& block) {
        const std::string key = keyOf(block);
        blocks.emplace(key, &block);
        const auto old = before.find(key);
        if (auto state = old != before.end() ? old->second : block.makeState()) {
            block.updateState(*state);
            states.emplace(key, std::move(state));
        }
        for (const auto& child: block.children()) {
            visit(*child);
        }
    };
    if (newContent) {
        visit(*newContent);
    }
    content = std::move(newContent);
    if (changed) {
        changed();
    }
}

const Block* BlockContents::find(const std::string& key) const {
    const auto it = blocks.find(key);
    return it == blocks.end() ? nullptr : it->second;
}

std::shared_ptr<BlockState> BlockContents::getState(const Block& block) const {
    const auto it = states.find(keyOf(block));
    return it == states.end() ? nullptr : it->second;
}

}  // namespace xoj::blocks
