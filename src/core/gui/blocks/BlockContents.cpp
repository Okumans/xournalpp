/*
 * Xournal++
 *
 * The blocks of a panel, without their widgets
 *
 * @license GNU GPLv2 or later
 */

#include "BlockContents.h"

#include <utility>  // for move
#include <vector>   // for vector

#include "gui/form/Field.h"  // for Field, isSame, PickedFile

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

json::Object BlockContents::values() const {
    json::Object all;
    const std::function<void(const Block&)> visit = [&](const Block& block) {
        if (const auto state = fieldState(block)) {
            all.push_back({block.id, state->value});
        }
        for (const auto& child: block.children()) {
            visit(*child);
        }
    };
    if (content) {
        visit(*content);
    }
    return all;
}

std::shared_ptr<FieldState> BlockContents::fieldState(const Block& block) const {
    return block.field() ? std::static_pointer_cast<FieldState>(getState(block)) : nullptr;
}

const Block* BlockContents::findId(const std::string& id) const {
    for (const auto& [key, block]: blocks) {
        if (block->id == id) {
            return block;
        }
    }
    return nullptr;
}

const Block* BlockContents::findField(const std::string& id) const {
    const Block* block = findId(id);
    return block && block->field() ? block : nullptr;
}

std::string BlockContents::setValue(const Block& block, const json::Value& given) {
    const FieldPart& part = *block.field();
    auto value = part.spec.field->accept(given);
    if (!value) {
        return "the value must be " + part.spec.field->describeValues();
    }
    const auto state = fieldState(block);
    state->value = std::move(*value);
    ++state->shown;
    state->memory.touched = false;
    state->changed = false;
    state->delayed.cancel();
    if (part.store) {
        const std::string refusal = part.store(state->value, nullptr);
        state->unstored = !refusal.empty();
        if (!refusal.empty()) {
            return refusal;
        }
    }
    if (changed) {
        changed();
    }
    return {};
}

void BlockContents::userChanged(const std::string& key, const json::Value& value, const form::PickedFile* picked) {
    const Block* block = find(key);
    const auto state = block ? fieldState(*block) : nullptr;
    if (!state) {
        return;
    }
    const auto held = content;  // Storing may make the script set another content
    const FieldPart& part = *block->field();
    state->value = value;
    if (picked && part.picked) {
        part.picked(*picked);
    }
    if (part.store) {
        std::string refusal = part.spec.field->refusal(value);
        if (refusal.empty() && part.spec.check) {
            refusal = part.spec.check(value, values());
        }
        if (refusal.empty()) {
            refusal = part.store(value, picked);
        }
        state->unstored = !refusal.empty();
    }
    if (part.change) {
        state->changed = true;
        changeSoon(key, *state, part.spec.field->changeDelayMs());
    }
}

void BlockContents::changeSoon(const std::string& key, FieldState& state, unsigned delayMs) {
    struct Due {
        BlockContents* contents;  ///< Its states hold the source, so it goes before them
        std::string key;
    };
    state.delayed.cancel();
    state.delayed = g_timeout_add_full(
            G_PRIORITY_DEFAULT, delayMs,
            +[](gpointer d) -> gboolean {
                const auto due = *static_cast<Due*>(d);
                due.contents->tellChange(due.key);
                return G_SOURCE_REMOVE;
            },
            new Due{this, key}, +[](gpointer d) { delete static_cast<Due*>(d); });
}

void BlockContents::tellChange(const std::string& key) {
    // What is called may take the panel away, and with it this
    const auto self = shared_from_this();
    const auto held = content;
    const Block* block = find(key);
    const auto state = block ? fieldState(*block) : nullptr;
    if (!state) {
        return;
    }
    state->delayed.cancel();
    const Action* action = block->field()->change.get();
    if (!std::exchange(state->changed, false) || !action) {
        return;
    }
    if (state->failing != action->identity()) {
        state->failing = action->identity();
        state->failures = 0;
    }
    // Else a message would come with each key
    constexpr int MOST_FAILURES = 3;
    if (state->failures >= MOST_FAILURES) {
        return;
    }
    const json::Value value = state->value;
    const json::Object all = values();
    const bool ok = action->call({all, &value, true, state->failures == 0});
    state->failures = ok ? 0 : state->failures + 1;
}

void BlockContents::flush() {
    std::vector<std::string> waiting;
    const std::function<void(const Block&)> visit = [&](const Block& block) {
        if (const auto state = fieldState(block); state && state->changed) {
            waiting.push_back(keyOf(block));
        }
        for (const auto& child: block.children()) {
            visit(*child);
        }
    };
    if (content) {
        visit(*content);
    }
    const auto self = shared_from_this();
    for (const std::string& key: waiting) {
        tellChange(key);
    }
}

void BlockContents::activate(const std::string& key) {
    const auto self = shared_from_this();
    flush();
    const auto held = content;  // Held: the action may set another one
    const Block* block = find(key);
    if (!block) {
        return;
    }
    const json::Object all = values();
    if (const FieldPart* part = block->field()) {
        if (part->run) {
            const json::Value value = fieldState(*block)->value;
            part->run->call({all, &value});
        }
    } else if (const Action* action = block->action()) {
        action->call({all});
    }
}

void BlockContents::settingChanged(const std::string& name, const json::Value& value) {
    const Block* block = findField(name);
    const auto state = block && block->field()->store ? fieldState(*block) : nullptr;
    // What the user is at stays
    if (!state || state->unstored || form::isSame(state->value, value)) {
        return;
    }
    state->value = value;
    ++state->shown;
    if (changed) {
        changed();
    }
}

void BlockContents::requestFocus(const Block& block) {
    focusKey = keyOf(block);
    focusAsked = g_get_monotonic_time();
    if (changed) {
        changed();
    }
}

std::string BlockContents::takeFocusRequest() {
    // Not long after it was asked for: a panel which is opened much later does not take the keyboard by that
    const bool late = g_get_monotonic_time() - focusAsked > G_TIME_SPAN_SECOND;
    std::string key = std::exchange(focusKey, {});
    return late ? std::string() : key;
}

}  // namespace xoj::blocks
