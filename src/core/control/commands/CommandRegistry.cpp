#include "CommandRegistry.h"

#include <algorithm>  // for find, find_if, any_of, upper_bound
#include <utility>    // for move

#include "enums/Action.enum.h"             // for Action_fromString
#include "gui/inputdevices/InputEvents.h"  // for KeyEvent
#include "util/raii/GObjectSPtr.h"         // for GObjectSPtr

#include "CanvasShortcut.h"  // for parseShortcut, matchesShortcut

namespace {
constexpr const char* WINDOW_PREFIX = "win.";
constexpr const char* ACTION_PREFIX = "cmd.";

GtkApplication* applicationOf(GtkApplicationWindow* window) {
    return window ? gtk_window_get_application(GTK_WINDOW(window)) : nullptr;
}
}  // namespace

struct CommandRegistry::Entry: public std::enable_shared_from_this<Entry> {
    Command command;
    CommandRegistry* registry = nullptr;
    xoj::util::GObjectSPtr<GSimpleAction> action;
    std::optional<xoj::commands::Shortcut> canvasKey;
};

CommandRegistry::CommandRegistry(std::function<void()> prepareRun): prepareRun(std::move(prepareRun)) {}

CommandRegistry::~CommandRegistry() {
    aliveFlag.invalidate();
    setWindow(nullptr);
    // The window may still have the actions
    for (const auto& entry: entries) {
        g_signal_handlers_disconnect_by_data(entry->action.get(), entry.get());
    }
}

auto CommandRegistry::add(CommandSpec spec) -> std::optional<xoj::util::Registration> {
    if (spec.id.empty() || findEntry(spec.id)) {
        return std::nullopt;
    }
    auto entry = std::make_shared<Entry>();
    entry->registry = this;
    entry->canvasKey = xoj::commands::parseShortcut(spec.canvasKey);
    const std::string name = makeActionName(spec.id);
    entry->command = {std::move(spec), WINDOW_PREFIX + name};

    const auto& checked = entry->command.spec.checked;
    entry->action.reset(checked ? g_simple_action_new_stateful(name.c_str(), nullptr, g_variant_new_boolean(*checked)) :
                                  g_simple_action_new(name.c_str(), nullptr),
                        xoj::util::adopt);
    g_signal_connect(entry->action.get(), "activate", G_CALLBACK(+[](GSimpleAction*, GVariant*, gpointer d) {
                         auto* e = static_cast<Entry*>(d);
                         e->registry->activate(e->shared_from_this());
                     }),
                     entry.get());
    updateEnabled(*entry);

    entries.insert(
            std::upper_bound(entries.begin(), entries.end(), entry->command.spec.place,
                             [](const CommandPlace& place, const auto& e) { return place < e->command.spec.place; }),
            entry);
    if (window) {
        addToWindow(*entry);
        // One which is added later comes after the menu, as it will every time
        if (const auto& spec = entry->command.spec;
            !spec.accelerator.empty() && spec.place.stage < CommandPlace::LATER) {
            orderAccelerator(spec.accelerator);
        }
    }
    notify(&CommandListener::commandAdded, entry->command);

    return xoj::util::Registration(aliveFlag.bind([this, weak = std::weak_ptr<Entry>(entry)]() {
        if (auto e = weak.lock()) {
            remove(e);
        }
    }));
}

/// The name of a GAction has fewer characters than an id: a folder of a plugin can have any name
auto CommandRegistry::makeActionName(std::string_view id) const -> std::string {
    std::string base = ACTION_PREFIX;
    for (const char c: id) {
        base += g_ascii_isalnum(c) || c == '.' || c == '-' ? c : '-';
    }
    std::string name = base;
    for (int i = 2; std::any_of(entries.begin(), entries.end(),
                                [&](const auto& e) { return e->command.action == WINDOW_PREFIX + name; });
         ++i) {
        name = base + "-" + std::to_string(i);
    }
    return name;
}

void CommandRegistry::addToWindow(const Entry& entry) {
    g_action_map_add_action(G_ACTION_MAP(window), G_ACTION(entry.action.get()));
    if (const std::string& accelerator = entry.command.spec.accelerator; !accelerator.empty()) {
        const char* accelerators[] = {accelerator.c_str(), nullptr};
        gtk_application_set_accels_for_action(applicationOf(window), entry.command.action.c_str(), accelerators);
    }
}

void CommandRegistry::orderAccelerator(const std::string& accelerator) {
    GtkApplication* app = applicationOf(window);
    char** actions = gtk_application_get_actions_for_accel(app, accelerator.c_str());
    std::vector<std::string> names;
    for (char** a = actions; a && *a; ++a) {
        names.emplace_back(*a);
    }
    g_strfreev(actions);

    auto has = [](const std::vector<std::string>& list, const std::string& name) {
        return std::find(list.begin(), list.end(), name) != list.end();
    };
    // As at the start: what was set up before the commands stays first, then come the commands which are added while
    // the program starts, then the actions of the menu, then the commands which are added later
    std::vector<std::string> order;
    std::vector<std::string> later;
    for (const auto& entry: entries) {
        if (has(names, entry->command.action)) {
            (entry->command.spec.place.stage < CommandPlace::LATER ? order : later).push_back(entry->command.action);
        }
    }
    for (const std::string& name: names) {
        if (!has(order, name) && !has(later, name) && !has(actionsBefore, name)) {
            order.push_back(name);
        }
    }
    order.insert(order.end(), later.begin(), later.end());
    // GTK keeps the position of an action which is set again: it has to be taken away first
    for (const std::string& name: order) {
        char** present = gtk_application_get_accels_for_action(app, name.c_str());
        const char* none[] = {nullptr};
        gtk_application_set_accels_for_action(app, name.c_str(), none);
        gtk_application_set_accels_for_action(app, name.c_str(), present);
        g_strfreev(present);
    }
}

void CommandRegistry::remove(const std::shared_ptr<Entry>& entry) {
    g_signal_handlers_disconnect_by_data(entry->action.get(), entry.get());
    if (window) {
        g_action_map_remove_action(G_ACTION_MAP(window), g_action_get_name(G_ACTION(entry->action.get())));
        if (!entry->command.spec.accelerator.empty()) {
            const char* none[] = {nullptr};
            gtk_application_set_accels_for_action(applicationOf(window), entry->command.action.c_str(), none);
        }
    }
    std::erase(entries, entry);
    notify(&CommandListener::commandRemoved, entry->command);
}

void CommandRegistry::setWindow(GtkApplicationWindow* win) {
    if (window) {
        g_object_remove_weak_pointer(G_OBJECT(window), reinterpret_cast<gpointer*>(&window));
    }
    window = win;
    if (window) {
        g_object_add_weak_pointer(G_OBJECT(window), reinterpret_cast<gpointer*>(&window));
    }
}

void CommandRegistry::attachWindow(GtkApplicationWindow* win) {
    setWindow(win);
    char** before = gtk_application_list_action_descriptions(applicationOf(window));
    actionsBefore.clear();
    for (char** a = before; a && *a; ++a) {
        actionsBefore.emplace_back(*a);
    }
    g_strfreev(before);
    for (const auto& entry: entries) {
        addToWindow(*entry);
    }
}

void CommandRegistry::detachWindow() { setWindow(nullptr); }

auto CommandRegistry::findEntry(std::string_view id) const -> Entry* {
    const auto it =
            std::find_if(entries.begin(), entries.end(), [id](const auto& e) { return e->command.spec.id == id; });
    return it == entries.end() ? nullptr : it->get();
}

auto CommandRegistry::find(std::string_view id) const -> const Command* {
    const Entry* entry = findEntry(id);
    return entry ? &entry->command : nullptr;
}

auto CommandRegistry::getCommands() const -> std::vector<const Command*> {
    std::vector<const Command*> commands;
    commands.reserve(entries.size());
    for (const auto& entry: entries) {
        commands.push_back(&entry->command);
    }
    return commands;
}

void CommandRegistry::updateEnabled(const Entry& entry) {
    g_simple_action_set_enabled(entry.action.get(), entry.command.spec.enabled && !blocked &&
                                                            !blockedGroups.contains(entry.command.spec.group.id));
}

void CommandRegistry::setEnabled(std::string_view id, bool enabled) {
    if (Entry* entry = findEntry(id)) {
        entry->command.spec.enabled = enabled;
        updateEnabled(*entry);
    }
}

void CommandRegistry::setChecked(std::string_view id, bool checked) {
    if (Entry* entry = findEntry(id); entry && entry->command.spec.checked) {
        entry->command.spec.checked = checked;
        g_simple_action_set_state(entry->action.get(), g_variant_new_boolean(checked));
    }
}

void CommandRegistry::setLabel(std::string_view id, std::string label) {
    Entry* entry = findEntry(id);
    if (entry && entry->command.spec.label != label) {
        entry->command.spec.label = std::move(label);
        notify(&CommandListener::commandLabelChanged, entry->command);
    }
}

void CommandRegistry::setBlocked(bool block) {
    blocked = block;
    for (const auto& entry: entries) {
        updateEnabled(*entry);
    }
}

void CommandRegistry::setGroupBlocked(const std::string& group, bool block) {
    if (block) {
        blockedGroups.insert(group);
    } else {
        blockedGroups.erase(group);
    }
    for (const auto& entry: entries) {
        updateEnabled(*entry);
    }
}

/// `entry` is a copy: a command may remove itself
void CommandRegistry::activate(std::shared_ptr<Entry> entry) {
    prepareRun();
    if (const auto checked = entry->command.spec.checked) {
        setChecked(entry->command.spec.id, !*checked);
    }
    if (entry->command.spec.run) {
        entry->command.spec.run();
    }
}

bool CommandRegistry::run(std::string_view id) {
    if (const Entry* entry = findEntry(id)) {
        if (!g_action_get_enabled(G_ACTION(entry->action.get()))) {
            return false;
        }
        g_action_activate(G_ACTION(entry->action.get()), nullptr);
        return true;
    }
    if (!window || !Action_fromString(id)) {
        return false;
    }
    const std::string name(id);
    for (GActionMap* map: {G_ACTION_MAP(window), G_ACTION_MAP(applicationOf(window))}) {
        GAction* action = g_action_map_lookup_action(map, name.c_str());
        if (action && g_action_get_enabled(action) && !g_action_get_parameter_type(action)) {
            g_action_activate(action, nullptr);
            return true;
        }
    }
    return false;
}

bool CommandRegistry::handleKey(const KeyEvent& event) {
    bool known = false;
    for (const auto& entry: entries) {
        if (entry->canvasKey && xoj::commands::matchesShortcut(*entry->canvasKey, event.keyval, event.state)) {
            known = true;
            if (g_action_get_enabled(G_ACTION(entry->action.get()))) {
                g_action_activate(G_ACTION(entry->action.get()), nullptr);
                break;  // `entries` may have changed
            }
        }
    }
    return known;
}

auto CommandRegistry::listen(CommandListener& listener) -> xoj::util::Registration {
    listeners.add(&listener);
    return xoj::util::Registration(aliveFlag.bind([this, l = &listener]() { listeners.remove(l); }));
}

void CommandRegistry::notify(void (CommandListener::*message)(const Command&), const Command& command) {
    listeners.tell([&](CommandListener& listener) { (listener.*message)(command); });
}
