/*
 * Xournal++
 *
 * The blocks of a panel, and what they keep. They are there without a widget too
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>     // for function
#include <memory>         // for shared_ptr
#include <string>         // for string
#include <unordered_map>  // for unordered_map

#include "Block.h"  // for Block, BlockState

namespace xoj::blocks {

/// Two blocks are the same if id and kind are
std::string keyOf(const Block& block);

class BlockContents final {
public:
    /// @param content the block which holds all others
    void set(std::shared_ptr<const Block> content);
    const std::shared_ptr<const Block>& getContent() const { return content; }

    /// The block of this key, or nullptr
    const Block* find(const std::string& key) const;
    std::shared_ptr<BlockState> getState(const Block& block) const;
    /// How many blocks have a state of this type
    template <class T>
    size_t countStates() const {
        size_t count = 0;
        for (const auto& [key, state]: states) {
            count += dynamic_cast<const T*>(state.get()) ? 1 : 0;
        }
        return count;
    }
    /// The first state of this type, in the order of the blocks
    template <class T>
    std::shared_ptr<T> firstState() const {
        const std::function<std::shared_ptr<T>(const Block&)> search = [&](const Block& block) -> std::shared_ptr<T> {
            if (auto state = std::dynamic_pointer_cast<T>(getState(block))) {
                return state;
            }
            for (const auto& child: block.children()) {
                if (auto state = search(*child)) {
                    return state;
                }
            }
            return nullptr;
        };
        return content ? search(*content) : nullptr;
    }

    /// Who shows them. There is one view at most
    std::function<void()> changed;

private:
    std::shared_ptr<const Block> content;
    std::unordered_map<std::string, const Block*> blocks;                 ///< By key
    std::unordered_map<std::string, std::shared_ptr<BlockState>> states;  ///< By key
};

}  // namespace xoj::blocks
