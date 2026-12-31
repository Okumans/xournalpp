/*
 * Xournal++
 *
 * The blocks of a panel, without their widgets
 *
 * @license GNU GPLv2 or later
 */

#include "BlockContents.h"

#include <utility>  // for move, exchange
#include <vector>   // for vector

#include "gui/form/Field.h"  // for Field, isSame, PickedFile

namespace xoj::blocks {

std::string keyOf(const Block& block) { return block.kind + " " + block.id; }

void FieldState::fromElsewhere(json::Value given) {
    value = std::move(given);
    ++revision;
    memory.reset();
    picked.reset();
    unstored = false;
    changed = false;
    delayed.cancel();
}

void FieldState::contentSet(const form::Field& field, const json::Value* stored) {
    if (!hasValue) {
        value = stored ? *stored : field.getDefault();
        hasValue = true;
        return;
    }
    // The options may be others now
    json::Value now = stored && !unstored ? *stored : field.effective(&value);
    if (!form::isSame(now, value)) {
        fromElsewhere(std::move(now));
    }
}

void FieldState::typed(json::Value given, bool tells, const form::PickedFile* file) {
    value = std::move(given);
    memory.typed();
    picked = file ? std::optional(*file) : std::nullopt;
    changed = changed || tells;
}

void FieldState::setByScript(json::Value given) { fromElsewhere(std::move(given)); }

bool FieldState::settingChanged(const json::Value& stored) {
    // What the user is at stays
    if (unstored || form::isSame(value, stored)) {
        return false;
    }
    fromElsewhere(stored);
    return true;
}

bool FieldState::takeChange() {
    // Else a message would come with each key
    constexpr int MOST_FAILURES = 3;
    delayed.cancel();
    return std::exchange(changed, false) && failures < MOST_FAILURES;
}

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
            all.push_back({block.id, state->getValue()});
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
    const auto self = shared_from_this();
    const auto held = content;  // Storing may make the script set another content
    const std::string key = keyOf(block);
    const auto state = fieldState(block);
    state->setByScript(std::move(*value));
    std::string refusal;
    if (part.store) {
        refusal = part.store(state->getValue(), nullptr);
        state->storeAnswered(refusal.empty());
    }
    if (valueSet) {
        valueSet(key);
    }
    storeRefused(key);
    if (changed) {
        changed();
    }
    return refusal;
}

std::string BlockContents::store(const FieldPart& part, const json::Value& value,
                                 const form::PickedFile* picked) const {
    std::string refusal = part.spec.field->refusal(value);
    if (refusal.empty() && part.spec.check) {
        refusal = part.spec.check(value, values());
    }
    return refusal.empty() ? part.store(value, picked) : refusal;
}

void BlockContents::storeRefused(const std::string& except) {
    if (storing) {
        return;
    }
    std::vector<std::string> waiting;
    for (const auto& [key, block]: blocks) {
        const auto state = fieldState(*block);
        if (state && key != except && block->field()->store && state->isUnstored()) {
            waiting.push_back(key);
        }
    }
    if (waiting.empty()) {
        return;
    }
    const auto held = content;
    storing = true;
    for (const std::string& key: waiting) {
        const Block* block = find(key);
        if (const auto state = block ? fieldState(*block) : nullptr) {
            state->storeAnswered(store(*block->field(), state->getValue(), state->getPicked()).empty());
        }
    }
    storing = false;
}

void BlockContents::userChanged(const std::string& key, const json::Value& value, const form::PickedFile* picked) {
    const Block* block = find(key);
    const auto state = block ? fieldState(*block) : nullptr;
    if (!state) {
        return;
    }
    const auto self = shared_from_this();
    const auto held = content;  // Storing may make the script set another content
    const FieldPart& part = *block->field();
    state->typed(value, part.change != nullptr, picked);
    if (picked && part.picked) {
        part.picked(*picked);
    }
    if (part.store) {
        state->storeAnswered(store(part, value, picked).empty());
    }
    if (part.change) {
        changeSoon(key, *state, part.spec.field->changeDelayMs());
    }
    storeRefused(key);
}

void BlockContents::changeSoon(const std::string& key, FieldState& state, unsigned delayMs) {
    struct Due {
        BlockContents* contents;  ///< Its states hold the source, so it goes before them
        std::string key;
    };
    state.delayChange(g_timeout_add_full(
            G_PRIORITY_DEFAULT, delayMs,
            +[](gpointer d) -> gboolean {
                const auto due = *static_cast<Due*>(d);
                due.contents->tellChange(due.key);
                return G_SOURCE_REMOVE;
            },
            new Due{this, key}, +[](gpointer d) { delete static_cast<Due*>(d); }));
}

void BlockContents::tellChange(const std::string& key) {
    // What is called may take the panel away, and with it this
    const auto self = shared_from_this();
    const auto held = content;
    const Block* block = find(key);
    const auto state = block ? fieldState(*block) : nullptr;
    const Action* action = state ? block->field()->change.get() : nullptr;
    if (!action || !state->hasChange()) {
        return;
    }
    // While it cannot be called, the change waits
    const auto later = [weak = weak_from_this(), key]() {
        if (const auto contents = weak.lock()) {
            contents->tellChange(key);
        }
    };
    if (action->postpone(later) || !state->takeChange()) {
        return;
    }
    const json::Value value = state->getValue();
    const json::Object all = values();
    state->changeAnswered(action->call({all, &value, true, state->countFailures() == 0}));
}

void BlockContents::flush() {
    std::vector<std::string> waiting;
    const std::function<void(const Block&)> visit = [&](const Block& block) {
        if (const auto state = fieldState(block); state && state->hasChange()) {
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
            const json::Value value = fieldState(*block)->getValue();
            part->run->call({all, &value});
        }
    } else if (const Action* action = block->action()) {
        action->call({all});
    }
}

void BlockContents::settingChanged(const std::string& name, const json::Value& value) {
    const Block* block = findField(name);
    const auto state = block && block->field()->store ? fieldState(*block) : nullptr;
    if (!state || !state->settingChanged(value)) {
        return;
    }
    const auto self = shared_from_this();
    const std::string key = keyOf(*block);
    if (valueSet) {
        valueSet(key);
    }
    storeRefused(key);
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
