#include "PluginController.h"

#include <memory>

#include "control/Control.h"
#include "gui/MainWindow.h"
#include "util/Assert.h"

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <algorithm>
#include <set>
#include <utility>

#include "control/commands/CommandRegistry.h"
#include "control/events/AppEvents.h"
#include "control/events/ChangeSet.h"
#include "control/settings/Settings.h"
#include "control/stylebar/StyleBarController.h"
#include "gui/GladeSearchpath.h"
#include "gui/Toast.h"
#include "gui/dialog/PluginDialog.h"
#include "util/PathUtil.h"
#include "util/PopupWindowWrapper.h"
#include "util/Util.h"
#include "util/i18n.h"

namespace {

constexpr unsigned PERMISSION_TOAST_SECONDS = 6;

void allow(xoj::plugin::PluginChoice& choice, const xoj::plugin::PermissionSet& permissions) {
    choice.allowedPermissions = permissions.serialize();
    choice.allowedPrograms = permissions.serializePrograms();
}

xoj::plugin::PermissionSet allowedBy(const xoj::plugin::PluginChoice& choice) {
    return xoj::plugin::PermissionSet::fromStored(*choice.allowedPermissions, choice.allowedPrograms);
}

std::string describeEscalation(const xoj::plugin::PermissionSet& requested, const xoj::plugin::PermissionSet& allowed,
                               bool wasRunning) {
    const auto added = requested.addedOver(allowed);
    if (added.isEverything()) {
        return wasRunning ? _("Stopped: it now asks for all permissions. Switch it on to allow this.") :
                            _("Not started: it now asks for all permissions. Switch it on to allow this.");
    }
    return wasRunning ? FS(_F("Stopped: it now asks for more permissions ({1}). Switch it on to allow this.") %
                           added.describeAdded()) :
                        FS(_F("Not started: it now asks for more permissions ({1}). Switch it on to allow this.") %
                           added.describeAdded());
}

/// The plugins of the folders in `path`, one for each, sorted by the name of the folder
std::vector<std::unique_ptr<Plugin>> loadAvailablePluginsFrom(const fs::path& path, Control* control) {
    if (!fs::is_directory(path)) {
        g_info("Skipping Plugin path, it is not a directory: %s", path.string().c_str());
        return {};
    }
    g_info("Loading plugins from: %s", path.string().c_str());

    std::vector<std::unique_ptr<Plugin>> returner;
    try {
        for (auto const& f: fs::directory_iterator(path)) {
            if (!f.is_directory()) {
                continue;
            }
            const auto& pluginPath = f.path();
            try {
                auto plugin = std::make_unique<Plugin>(control, pluginPath.filename().string(), pluginPath);
                if (!plugin->isValid()) {
                    g_warning("Error loading plugin \"%s\"", f.path().string().c_str());
                    continue;
                }
                returner.emplace_back(std::move(plugin));
            } catch (const std::exception& e) {
                g_warning("Error loading plugin \"%s\": %s", f.path().string().c_str(), e.what());
            }
        }
    } catch (const fs::filesystem_error& e) {
        g_warning("Could not open plugin dir: \"%s\": %s", path.string().c_str(), e.what());
    }
    std::sort(returner.begin(), returner.end(),
              [](const auto& a, const auto& b) { return a->getPath() < b->getPath(); });
    return returner;
}

}  // namespace

PluginController::PluginController(Control* control): control(control) {
    // Todo(fabian) move those search paths into PathUtils
    auto searchPath = control->getGladeSearchPath()->getFirstSearchPath();
    const fs::path shipped = fs::weakly_canonical(searchPath /= "../plugins");
    const fs::path ofTheUser = Util::getConfigSubfolder("plugins");

    choices = std::make_unique<xoj::plugin::PluginChoices>(*control->getSettings());
    settingsChanged = control->getEvents().subscribe(
            xoj::events::Event::SETTINGS,
            {[control](const xoj::events::ChangeSet&) { control->getStyleBarController()->notifyChanged(); }, {}});

    // The user's first: they win over a shipped one with the same id
    std::set<std::string> ofUser;
    for (const fs::path& folder: {ofTheUser, shipped}) {
        const bool isShipped = folder == shipped && folder != ofTheUser;
        std::set<std::string> here;
        for (auto& plugin: loadAvailablePluginsFrom(folder, control)) {
            const xoj::plugin::PluginCopy copy{plugin->getPath(), plugin->isDefaultEnabled()};
            if (isShipped && ofUser.contains(plugin->getId())) {
                slotOf(plugin->getId())->identity.copies.push_back(copy);
                continue;
            }
            bool refused = false;
            if (!here.insert(plugin->getId()).second || slotOf(plugin->getId())) {
                if (slotOf(plugin->getName())) {
                    plugin->refuse(FS(_F("Not loaded: other plugins already have its id \"{1}\" and the name of its "
                                         "folder \"{2}\" as their id. Change its id or rename its folder.") %
                                      plugin->getId() % plugin->getName()));
                    g_warning("Plugin \"%s\": %s", char_cast(copy.path.u8string().c_str()),
                              plugin->getLoadProblem().c_str());
                    refused = true;
                    plugin->setId(std::string(char_cast(copy.path.u8string())));  // Only to find it in this list
                } else {
                    g_warning("Plugin \"%s\": the id \"%s\" is taken. It gets another one.",
                              char_cast(copy.path.u8string().c_str()), plugin->getId().c_str());
                    plugin->setId(plugin->getName());
                }
            }
            if (!isShipped && !refused) {
                ofUser.insert(plugin->getId());
            }
            const std::string id = plugin->getId();
            const std::string name = plugin->getName();
            slots.push_back(Slot{{id, {copy}}, {}, name, std::move(plugin), isShipped});
            slots.back().refused = refused;
        }
    }
    std::sort(slots.begin(), slots.end(), [](const Slot& a, const Slot& b) {
        return std::tie(a.name, a.identity.copies.front().path) < std::tie(b.name, b.identity.copies.front().path);
    });

    const bool adoptingOlderVersion = !choices->hasAdoptedPermissions();
    bool needSave = false;
    std::vector<std::string> escalated;
    std::vector<std::string> awaitingApproval;
    for (size_t rank = 0; rank < slots.size(); ++rank) {
        Slot& slot = slots[rank];
        slot.plugin->setRank(rank);
        slot.plugin->setHost(this);
        if (slot.refused) {
            continue;
        }
        slot.choice = choices->read(slot.identity);

        if (slot.choice.on) {
            if (adoptingOlderVersion && !slot.shipped && !slot.choice.allowedPermissions.has_value() &&
                slot.plugin->getPermissions().programsProblem().empty()) {
                // First start of this version with the plugin already on: take what it lists now as allowed
                allow(slot.choice, slot.plugin->getPermissions());
                needSave = true;
            }
            const auto check = checkStartPermissions(slot, false, needSave);
            if (check == StartPermission::ESCALATED) {
                escalated.push_back(slot.name);
            } else if (check == StartPermission::NEEDS_APPROVAL) {
                awaitingApproval.push_back(slot.name);
            }
        }
        slot.plugin->setEnabled(slot.choice.on);
    }
    if (adoptingOlderVersion) {
        choices->markPermissionsAdopted();
    }
    if (needSave) {
        save();
    }
    for (Slot& slot: slots) {
        slot.plugin->loadScript();
    }
    if (!escalated.empty() || !awaitingApproval.empty()) {
        std::string message;
        if (!escalated.empty() && !awaitingApproval.empty()) {
            message = FS(_F("{1} plugins were not started: check their permissions in the plugin manager.") %
                         (escalated.size() + awaitingApproval.size()));
        } else if (!escalated.empty()) {
            if (escalated.size() == 1) {
                message = FS(_F("\"{1}\" was not started: it asks for more permissions.") % escalated.front());
            } else {
                message = FS(_F("{1} plugins were not started: they ask for more permissions.") % escalated.size());
            }
        } else {
            if (awaitingApproval.size() == 1) {
                message = FS(_F("\"{1}\" was not started: waiting for your approval.") % awaitingApproval.front());
            } else {
                message = FS(_F("{1} plugins were not started: waiting for your approval.") % awaitingApproval.size());
            }
        }
        showPermissionToast(std::move(message));
    }
}

PluginController::~PluginController() { aliveFlag.invalidate(); }

void PluginController::registerToolbar() {
    for (Slot& slot: slots) {
        slot.plugin->registerToolbar();
    }
}

void PluginController::stopBackgroundWork() {
    for (Slot& slot: slots) {
        slot.plugin->stopBackgroundWork();
    }
    for (auto& plugin: retired) {
        plugin->stopBackgroundWork();
    }
}

void PluginController::showPluginManager() {
    xoj::popup::PopupWindowWrapper<PluginDialog> dlg(control, *this);
    dlg.show(control->getGtkWindow());
}

std::vector<std::string> PluginController::getIds() const {
    std::vector<std::string> ids;
    for (const Slot& slot: slots) {
        ids.push_back(slot.identity.id);
    }
    return ids;
}

auto PluginController::slotOf(const std::string& id) const -> const Slot* {
    const auto it = std::find_if(slots.begin(), slots.end(), [&](const Slot& s) { return s.identity.id == id; });
    return it == slots.end() ? nullptr : &*it;
}

auto PluginController::slotOf(const std::string& id) -> Slot* {
    return const_cast<Slot*>(std::as_const(*this).slotOf(id));
}

auto PluginController::slotOf(const Plugin& plugin) -> Slot* {
    const auto it = std::find_if(slots.begin(), slots.end(), [&](const Slot& s) { return s.plugin.get() == &plugin; });
    return it == slots.end() ? nullptr : &*it;
}

void PluginController::stopProgram(const std::string& id, int program) {
    if (Slot* slot = slotOf(id)) {
        slot->plugin->stopProcess(program);
    }
}

const Plugin* PluginController::find(const std::string& id) const {
    const Slot* slot = slotOf(id);
    return slot ? slot->plugin.get() : nullptr;
}

bool PluginController::isOn(const std::string& id) const {
    const Slot* slot = slotOf(id);
    return slot && slot->choice.on;
}

bool PluginController::canBeSwitchedOn(const std::string& id) const {
    const Slot* slot = slotOf(id);
    return slot && !slot->refused;
}

bool PluginController::areButtonsHidden(const std::string& id) const {
    const Slot* slot = slotOf(id);
    return slot && slot->choice.buttonsHidden;
}

bool PluginController::isRestartAdvised(const std::string& id) const {
    const Slot* slot = slotOf(id);
    return slot && slot->restartAdvised;
}

bool PluginController::isShipped(const std::string& id) const {
    const Slot* slot = slotOf(id);
    return slot && slot->shipped;
}

const std::string& PluginController::getPermissionProblem(const std::string& id) const {
    static const std::string empty;
    const Slot* slot = slotOf(id);
    return slot ? slot->permissionProblem : empty;
}

std::optional<xoj::plugin::PermissionSet> PluginController::permissionsNeedingApproval(const std::string& id) {
    Slot* slot = slotOf(id);
    if (!slot || slot->shipped) {
        return std::nullopt;
    }
    if (!slot->plugin->isStarted()) {
        const auto rank = static_cast<size_t>(slot - slots.data());
        slot->plugin = makePlugin(*slot, rank);
    }
    const auto& requested = slot->plugin->getPermissions();
    // Of a plugin which will not be loaded there is nothing to ask: the manager says why
    if (requested.isEmpty() || !requested.programsProblem().empty()) {
        return std::nullopt;
    }
    if (slot->choice.allowedPermissions.has_value()) {
        const auto allowed = allowedBy(slot->choice);
        if (requested.isSubsetOf(allowed)) {
            return std::nullopt;
        }
    }
    return requested;
}

void PluginController::approveAndSetOn(const std::string& id, const xoj::plugin::PermissionSet& approved) {
    Slot* slot = slotOf(id);
    if (!slot) {
        return;
    }
    allow(slot->choice, approved);
    slot->permissionProblem.clear();
    slot->choice.on = true;
    slot->reloadedByItself = false;
    save();
    apply(*slot);
}

void PluginController::save() {
    std::vector<std::pair<xoj::plugin::PluginIdentity, xoj::plugin::PluginChoice>> all;
    for (const Slot& slot: slots) {
        if (!slot.refused) {
            all.emplace_back(slot.identity, slot.choice);
        }
    }
    choices->write(all);
}

void PluginController::setOn(const std::string& id, bool on) {
    Slot* slot = slotOf(id);
    if (!slot || slot->refused || slot->choice.on == on) {
        return;
    }
    slot->choice.on = on;
    slot->reloadedByItself = false;
    save();
    apply(*slot);
}

void PluginController::setButtonsHidden(const std::string& id, bool hidden) {
    Slot* slot = slotOf(id);
    if (!slot || slot->choice.buttonsHidden == hidden) {
        return;
    }
    slot->choice.buttonsHidden = hidden;
    save();
    control->getSettings()->customSettingsChanged(SettingsGroup::Toolbar);
    notify(id);
}

void PluginController::reload(const std::string& id) {
    if (Slot* slot = slotOf(id); slot && slot->choice.on) {
        slot->reloadWanted = true;
        slot->reloadedByItself = false;
        apply(*slot);
    }
}

std::unique_ptr<Plugin> PluginController::makePlugin(const Slot& slot, size_t rank) {
    auto plugin = std::make_unique<Plugin>(control, slot.name, slot.identity.copies.front().path);
    // The folder may have changed, but not what the plugin is called: the settings and the toolbar layout know it so
    plugin->setId(slot.identity.id);
    plugin->setRank(rank);
    plugin->setHost(this);
    return plugin;
}

void PluginController::showPermissionToast(std::string message) {
    control->runWhenWindowIsShown(aliveFlag.bind([this, message = std::move(message)]() {
        if (MainWindow* win = control->getWindow()) {
            xoj::gui::showToast(win->getToastOverlay(), message, PERMISSION_TOAST_SECONDS);
        }
    }));
}

auto PluginController::checkStartPermissions(Slot& slot, bool wasRunning, bool& needSave) -> StartPermission {
    if (slot.shipped) {
        return StartPermission::ALLOWED;
    }
    const auto& requested = slot.plugin->getPermissions();
    if (!requested.programsProblem().empty()) {
        return StartPermission::ALLOWED;  // loadScript() refuses it. Nothing is kept as allowed
    }
    if (!slot.choice.allowedPermissions.has_value()) {
        if (requested.isEmpty()) {
            allow(slot.choice, requested);
            needSave = true;
            return StartPermission::ALLOWED;
        }
        slot.choice.on = false;
        slot.permissionProblem = _("Not started: waiting for your approval. Switch it on to review its permissions.");
        needSave = true;
        return StartPermission::NEEDS_APPROVAL;
    }
    const auto allowed = allowedBy(slot.choice);
    if (!requested.isSubsetOf(allowed)) {
        slot.choice.on = false;
        slot.permissionProblem = describeEscalation(requested, allowed, wasRunning);
        needSave = true;
        return StartPermission::ESCALATED;
    }
    if (!requested.sameGrant(allowed)) {
        allow(slot.choice, requested);
        needSave = true;
    }
    return StartPermission::ALLOWED;
}

void PluginController::apply(Slot& slot) {
    if (slot.plugin->isRunning()) {
        return;  // scriptReturned() comes back to this
    }
    if (slot.plugin->isStarted() && (slot.reloadWanted || !slot.choice.on)) {
        // It may be what blocks the application
        slot.plugin->cancelJob();
    }
    if (control->isBlocked()) {
        // onUnload() and initUi() may change the document
        control->runWhenUnblocked(aliveFlag.bind([this, id = slot.identity.id]() { applyLater(id); }));
        return;
    }
    const bool started = slot.plugin->isStarted();
    const bool wanted = slot.choice.on;
    const bool again = std::exchange(slot.reloadWanted, false) && started && wanted;
    if (!again && started == wanted) {
        notify(slot.identity.id);
        return;
    }
    const auto rank = static_cast<size_t>(&slot - slots.data());
    if (started) {
        if (!slot.plugin->unload()) {
            return;
        }
        if (slot.plugin->hasOwnWindows()) {
            slot.restartAdvised = true;
            retired.push_back(std::move(slot.plugin));
        }
        slot.plugin = makePlugin(slot, rank);
    } else if (wanted) {
        // Re-read plugin.ini in case the folder changed while the plugin was off
        slot.plugin = makePlugin(slot, rank);
    }
    if (wanted) {
        bool needSave = false;
        const auto check = checkStartPermissions(slot, started, needSave);
        if (needSave) {
            save();
        }
        if (check != StartPermission::ALLOWED) {
            if (check == StartPermission::ESCALATED) {
                showPermissionToast(
                        started ? FS(_F("\"{1}\" was stopped: it asks for more permissions.") % slot.name) :
                                  FS(_F("\"{1}\" was not started: it asks for more permissions.") % slot.name));
            } else {
                showPermissionToast(FS(_F("\"{1}\" was not started: waiting for your approval.") % slot.name));
            }
            notify(slot.identity.id);
            return;
        }
        slot.permissionProblem.clear();
        // Kept: a load which calls back finds the plugin in its place
        Plugin* plugin = slot.plugin.get();
        plugin->setEnabled(true);
        plugin->loadScript();
        plugin->registerToolbar();
    }
    notify(slot.identity.id);
}

void PluginController::applyLater(const std::string& id) {
    // Never at once: the script, or one of its windows, is on the stack
    aliveFlag.post([this, id]() {
        if (Slot* slot = slotOf(id)) {
            apply(*slot);
        }
    });
}

void PluginController::requestFromScript(Plugin& plugin, PluginRequest request) {
    Slot* slot = slotOf(plugin);
    if (!slot) {
        return;
    }
    if (request == PluginRequest::SWITCH_OFF) {
        if (!slot->choice.on) {
            return;
        }
        slot->choice.on = false;
        save();
    } else if (plugin.isStarting() && slot->reloadedByItself) {
        g_warning("Plugin \"%s\" asked to be reloaded again while it was loaded: this is not done", slot->name.c_str());
        return;
    } else {
        slot->reloadWanted = true;
        slot->reloadedByItself = true;
    }
    // Its timers and programs must not come between the request and the unloading
    plugin.stopBackgroundWork();
    applyLater(slot->identity.id);
}

void PluginController::scriptReturned(Plugin& plugin) {
    if (Slot* slot = slotOf(plugin); slot && (slot->reloadWanted || slot->choice.on != plugin.isStarted())) {
        applyLater(slot->identity.id);
    }
}

xoj::util::Registration PluginController::listen(std::function<void(const std::string&)> changed) {
    return listeners.add(std::move(changed));
}

xoj::util::Registration PluginController::listenToLeavingFields(std::function<void(const PluginFieldGroup&)> leaving) {
    return leavingListeners.add(std::move(leaving));
}

void PluginController::fieldsLeave(Plugin&, const PluginFieldGroup& group) { leavingListeners.tell(group); }

void PluginController::fieldsChanged(Plugin& plugin) {
    if (const Slot* slot = slotOf(plugin)) {
        notify(slot->identity.id);
    }
    control->getStyleBarController()->notifyChanged();
}

void PluginController::notify(const std::string& id) { listeners.tell(id); }

#else
PluginController::PluginController(Control* control): control(control) {}
PluginController::~PluginController() = default;
void PluginController::registerToolbar() {}
void PluginController::stopBackgroundWork() {}
void PluginController::showPluginManager() {}
bool PluginController::areButtonsHidden(const std::string&) const { return false; }
#endif
