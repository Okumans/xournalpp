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
#include <optional>       // for optional
#include <string>         // for string
#include <unordered_map>  // for unordered_map

#include "gui/form/Field.h"         // for PickedFile
#include "gui/form/FormItem.h"      // for FieldMemory
#include "util/raii/GSourceURef.h"  // for GSourceURef

#include "Block.h"  // for Block, BlockState

namespace xoj::blocks {

/**
 * What a field keeps while its block is there, also without a widget. It is changed by what happens only, and each of
 * these functions leaves all of it right
 */
class FieldState final: public BlockState {
public:
    const json::Value& getValue() const { return value; }
    form::FieldMemory& getMemory() { return memory; }
    /// Counted up by each value which came from elsewhere: it goes over what is in the control
    unsigned getRevision() const { return revision; }
    /// Of a setting: the value of the user was refused
    bool isUnstored() const { return unstored; }
    /// `change` has not heard of the value
    bool hasChange() const { return changed; }
    /// Of a setting: it was changed elsewhere while the user typed here. What they typed is stored when they leave
    bool isHeldBack() const { return heldBack; }
    /// The file the user picked for this value, or nullptr
    const form::PickedFile* getPicked() const { return picked ? &*picked : nullptr; }
    /// Of `change`, in a row
    int countFailures() const { return failures; }

    /// The content is set, for the first time or again. @param stored what the setting has, or nullptr: it is none
    void contentSet(const form::Field& field, const json::Value* stored);
    /// The user has given a value. @param tells whether `change` is to hear of it
    void typed(json::Value given, bool tells, const form::PickedFile* file);
    /// The script has set it
    void setByScript(json::Value given);
    /// The setting of this field may have another value now. @param typing whether the user is typing in the field
    /// @return whether the field shows something else than before, or says so
    bool settingChanged(const json::Value& stored, bool typing = false);
    /// The setting was stored, or refused. @param why what is to be told at once, if `check` does not tell it
    void storeAnswered(bool accepted, const std::string& why = {});
    /// The user has left the field: what was held back is to be stored
    void release() { heldBack = false; }
    /// `change` is to be called `in` a while
    void delayChange(guint source) { delayed = source; }
    /// That while is over: the source is no more
    void changeDue() { delayed.consume(); }
    /// `change` is called now. @return false if there is nothing to tell, or it has failed too often
    bool takeChange();
    void changeAnswered(bool ok) { failures = ok ? 0 : failures + 1; }

private:
    void fromElsewhere(json::Value given);

    json::Value value;
    form::FieldMemory memory;
    std::optional<form::PickedFile> picked;
    std::optional<json::Value> storedSeen;  ///< Of a setting: what it was last known to have
    bool heldBack = false;                  ///< See isHeldBack()
    bool renewed = false;                   ///< The content was set again since the user last changed the value
    unsigned revision = 0;
    bool hasValue = false;
    bool unstored = false;
    bool changed = false;
    int failures = 0;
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
    /// The user has left the field of this key
    void userLeft(const std::string& key);
    /// The setting of this name has another value
    void settingChanged(const std::string& name, const json::Value& value);
    /// What the block shows is drawn again before the next frame it is seen in. @return false if it is no drawing
    bool redraw(const Block& block);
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
    /// The value of the field of this key came from elsewhere: its control takes it at once, before the next key
    std::function<void(const std::string& key)> valueSet;
    /// Whether the user is typing in the field of this key now
    std::function<bool(const std::string& key)> isTypedIn;

private:
    /// Stores what was refused and is accepted now, until nothing more is: one value may wait for another.
    /// @param except not tried before something else was stored. @return whether something was stored
    bool storeRefused(const std::string& except);
    /// Stores the value of the field, if `check` and the setting take it. @return whether they do
    bool store(const FieldPart& part, FieldState& state, const form::PickedFile* picked) const;
    /// Calls `change` of this field
    void tellChange(const std::string& key);
    void changeSoon(const std::string& key, FieldState& state, unsigned delayMs);
    std::shared_ptr<FieldState> fieldState(const Block& block) const;

    bool storing = false;  ///< Storing tells of the setting, which asks for storing
    std::string focusKey;
    gint64 focusAsked = 0;
    std::shared_ptr<const Block> content;
    std::unordered_map<std::string, const Block*> blocks;                 ///< By key
    std::unordered_map<std::string, std::shared_ptr<BlockState>> states;  ///< By key
};

}  // namespace xoj::blocks
