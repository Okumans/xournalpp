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

#include "gui/form/FormItem.h"      // for FieldMemory
#include "util/raii/GSourceURef.h"  // for GSourceURef

#include "Block.h"  // for Block, BlockState

namespace xoj::blocks {

/// What a field keeps while its block is there, also without a widget
class FieldState final: public BlockState {
public:
    json::Value value;
    form::FieldMemory memory;
    /// Counted up by each value which came from elsewhere: it goes over what is in the control
    unsigned shown = 0;
    bool hasValue = false;
    bool unstored = false;           ///< Of a setting: the value of the user was refused
    bool changed = false;            ///< and `change` has not heard of it
    int failures = 0;                ///< Of `change`, in a row
    const void* failing = nullptr;   ///< The function which they are of
    xoj::util::GSourceURef delayed;  ///< Until `change` is called
};

/// Two blocks are the same if id and kind are
std::string keyOf(const Block& block);

class BlockContents final: public std::enable_shared_from_this<BlockContents> {
public:
    /// @param content the block which holds all others
    void set(std::shared_ptr<const Block> content);
    const std::shared_ptr<const Block>& getContent() const { return content; }

    /// Those of all fields, by their id, in the order of the blocks
    json::Object values() const;
    /// The block of this id, or nullptr
    const Block* findId(const std::string& id) const;
    /// The block with the field of this id, or nullptr
    const Block* findField(const std::string& id) const;
    /// Puts a value into the field, also over what the user typed. Calls nothing. @return why not, or an empty text
    std::string setValue(const Block& block, const json::Value& value);
    /// The user has changed the value
    void userChanged(const std::string& key, const json::Value& value, const form::PickedFile* picked);
    /// Calls `change` of all fields which wait for that
    void flush();
    /// Calls what a press on the block of this key does
    void activate(const std::string& key);
    /// The setting of this name has another value
    void settingChanged(const std::string& name, const json::Value& value);
    /// The block is to get the keyboard, by the view which shows it, if that is soon
    void requestFocus(const Block& block);
    /// The key of the block which is to have it, once
    std::string takeFocusRequest();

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
    /// Calls `change` of this field
    void tellChange(const std::string& key);
    void changeSoon(const std::string& key, FieldState& state, unsigned delayMs);
    std::shared_ptr<FieldState> fieldState(const Block& block) const;

    std::string focusKey;
    gint64 focusAsked = 0;
    std::shared_ptr<const Block> content;
    std::unordered_map<std::string, const Block*> blocks;                 ///< By key
    std::unordered_map<std::string, std::shared_ptr<BlockState>> states;  ///< By key
};

}  // namespace xoj::blocks
