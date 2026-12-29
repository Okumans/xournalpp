#include "SettingsDialogPluginTab.h"

#ifdef ENABLE_PLUGINS

#include <algorithm>  // for find, stable_sort
#include <utility>    // for move
#include <vector>     // for vector

#include "control/Control.h"           // for Control
#include "control/events/AppEvents.h"  // for AppEvents
#include "control/events/ChangeSet.h"  // for ChangeSet
#include "gui/form/Field.h"            // for Field
#include "gui/form/Form.h"             // for Form, setGroupTexts
#include "plugin/Plugin.h"             // for Plugin, PluginFieldGroup
#include "plugin/PluginController.h"   // for PluginController
#include "plugin/PluginSettings.h"     // for PluginSettings
#include "util/Json.h"                 // for parse, write
#include "util/i18n.h"                 // for _, _F, FS

namespace json = xoj::json;
using xoj::form::Form;
using xoj::form::FormField;
using xoj::plugin::PluginSettings;

struct SettingsDialogPluginTab::Entry {
    std::string plugin;  ///< Its id
    std::string pluginName;
    std::weak_ptr<const PluginFieldGroup> group;
    std::unique_ptr<Form> form;
    AdwPreferencesGroup* widget = nullptr;  ///< Belongs to the page
};

namespace {
/// What is stored for the fields. Broken texts are left out
json::Object storedValues(Settings& settings, const std::string& plugin, const PluginFieldGroup& group) {
    const PluginSettings stored(settings, plugin);
    json::Object values;
    for (const FormField& field: group.fields) {
        const std::string& id = field.field->getId();
        if (const auto text = stored.get(id)) {
            if (auto value = json::parse(*text)) {
                values.push_back({id, std::move(*value)});
            }
        }
    }
    return values;
}

/// The fields for a form which may be there longer than the script
std::vector<FormField> fieldsOf(const std::shared_ptr<const PluginFieldGroup>& group) {
    std::vector<FormField> fields = group->fields;
    for (size_t n = 0; n < fields.size(); ++n) {
        if (fields[n].check) {
            fields[n].check = [weak = std::weak_ptr(group), n](const json::Value& value, const json::Object& values) {
                const auto alive = weak.lock();
                return alive ? alive->fields[n].check(value, values) : std::string();
            };
        }
    }
    return fields;
}
}  // namespace

SettingsDialogPluginTab::SettingsDialogPluginTab(Control& control, AdwPreferencesWindow* window):
        control(control), plugins(*control.getPluginController()), window(window) {
    page.reset(adw_preferences_page_new(), xoj::util::refsink);
    adw_preferences_page_set_title(ADW_PREFERENCES_PAGE(page.get()), _("Plugins"));
    adw_preferences_page_set_icon_name(ADW_PREFERENCES_PAGE(page.get()), "application-x-addon-symbolic");
    update();
    updatePage();
    // Later: a script may be running
    changed = plugins.listen([this](const std::string&) {
        aliveFlag.post([this]() {
            update();
            updatePage();
        });
    });
    leaving = plugins.listenToLeavingFields([this](const PluginFieldGroup& group) {
        for (Entry& entry: entries) {
            if (entry.group.lock().get() == &group) {
                storeEntry(entry, {});
            }
        }
    });
    stored = control.getEvents().subscribe(xoj::events::Event::SETTINGS,
                                           {[this](const xoj::events::ChangeSet& set) {
                                                for (Entry& entry: entries) {
                                                    const auto names = set.settings.find(entry.plugin);
                                                    const auto group = entry.group.lock();
                                                    if (names == set.settings.end() || !group) {
                                                        continue;
                                                    }
                                                    const json::Object values = storedValues(
                                                            *this->control.getSettings(), entry.plugin, *group);
                                                    for (const std::string& name: names->second.names) {
                                                        entry.form->showStored(name, xoj::form::find(values, name));
                                                    }
                                                }
                                            },
                                            {}});
}

SettingsDialogPluginTab::~SettingsDialogPluginTab() {
    if (tickCallback != 0) {
        gtk_widget_remove_tick_callback(page.get(), tickCallback);
    }
}

void SettingsDialogPluginTab::update() {
    struct Wanted {
        const Plugin* plugin;
        std::string id;
        std::shared_ptr<const PluginFieldGroup> group;
    };
    std::vector<Wanted> wanted;
    for (const std::string& id: plugins.getIds()) {
        const Plugin* plugin = plugins.find(id);
        for (const auto& group: plugin->getFieldGroups()) {
            wanted.push_back({plugin, id, group});
        }
    }
    std::stable_sort(wanted.begin(), wanted.end(), [](const Wanted& a, const Wanted& b) {
        return g_utf8_collate(a.plugin->getName().c_str(), b.plugin->getName().c_str()) < 0;
    });

    const auto isWanted = [&](const Entry& entry) {
        const auto group = entry.group.lock();
        return group && std::any_of(wanted.begin(), wanted.end(), [&](const Wanted& w) { return w.group == group; });
    };
    for (auto entry = entries.begin(); entry != entries.end();) {
        if (isWanted(*entry)) {
            ++entry;
        } else {
            adw_preferences_page_remove(ADW_PREFERENCES_PAGE(page.get()), entry->widget);
            entry = entries.erase(entry);
        }
    }

    // Both lists have the same order: what is missing goes in between
    auto next = entries.begin();
    GtkWidget* above = nullptr;
    for (const Wanted& w: wanted) {
        if (next == entries.end() || next->group.lock() != w.group) {
            Entry entry{w.id, w.plugin->getName(), w.group,
                        std::make_unique<Form>(fieldsOf(w.group), storedValues(*control.getSettings(), w.id, *w.group)),
                        ADW_PREFERENCES_GROUP(adw_preferences_group_new())};
            const std::string& title = w.group->title;
            xoj::form::setGroupTexts(entry.widget, title.empty() ? entry.pluginName : entry.pluginName + ": " + title,
                                     w.group->description);
            entry.form->addTo(entry.widget);
            adw_preferences_page_add(ADW_PREFERENCES_PAGE(page.get()), entry.widget);
            auto* widget = GTK_WIDGET(entry.widget);
            // A page only adds at the end. Moving the others would take the keyboard from them
            if (GtkWidget* box = gtk_widget_get_parent(widget); GTK_IS_BOX(box)) {
                gtk_box_reorder_child_after(GTK_BOX(box), widget, above);
            }
            next = entries.insert(next, std::move(entry));
        }
        above = GTK_WIDGET(next->widget);
        ++next;
    }
}

void SettingsDialogPluginTab::updatePage() {
    const bool wanted = !entries.empty();
    if (wanted == pageShown) {
        return;
    }
    pageShown = wanted;
    if (wanted) {
        adw_preferences_window_add(window, ADW_PREFERENCES_PAGE(page.get()));
    } else {
        adw_preferences_window_remove(window, ADW_PREFERENCES_PAGE(page.get()));
    }
}

void SettingsDialogPluginTab::showPlugin(const std::string& id) {
    const auto entry = std::find_if(entries.begin(), entries.end(), [&](const Entry& e) { return e.plugin == id; });
    if (entry == entries.end()) {
        return;
    }
    adw_preferences_window_set_visible_page(window, ADW_PREFERENCES_PAGE(page.get()));
    pluginToShow = id;
    framesToWait = 2;
    if (tickCallback == 0) {
        tickCallback = gtk_widget_add_tick_callback(
                page.get(),
                +[](GtkWidget*, GdkFrameClock*, gpointer d) -> gboolean {
                    auto* self = static_cast<SettingsDialogPluginTab*>(d);
                    if (--self->framesToWait > 0) {
                        return G_SOURCE_CONTINUE;
                    }
                    self->tickCallback = 0;
                    self->goToPluginToShow();
                    return G_SOURCE_REMOVE;
                },
                this, nullptr);
    }
}

void SettingsDialogPluginTab::goToPluginToShow() {
    const auto entry =
            std::find_if(entries.begin(), entries.end(), [&](const Entry& e) { return e.plugin == pluginToShow; });
    if (entry == entries.end()) {
        return;
    }
    entry->form->focusFirst();
    // The focus brings only the row into view: its heading goes to the top
    auto* group = GTK_WIDGET(entry->widget);
    GtkWidget* scrolled = gtk_widget_get_ancestor(group, GTK_TYPE_SCROLLED_WINDOW);
    graphene_rect_t bounds;
    if (scrolled && gtk_widget_compute_bounds(group, gtk_widget_get_parent(group), &bounds)) {
        gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scrolled)), bounds.origin.y);
    }
}

void SettingsDialogPluginTab::store(const std::function<void(const std::string&)>& tell) {
    for (Entry& entry: entries) {
        storeEntry(entry, tell);
    }
}

void SettingsDialogPluginTab::storeEntry(Entry& entry, const std::function<void(const std::string&)>& tell) {
    PluginSettings settings(*control.getSettings(), entry.plugin);
    for (const Form::Change& change: entry.form->takeChanges()) {
        const std::string& id = change.field.getId();
        std::string refusal = change.refusal;
        if (refusal.empty()) {
            const auto text = settings.get(id);
            const auto old = text ? json::parse(*text) : std::nullopt;
            // Also if the value is the old one: a path from the script becomes one of the user
            const bool picked = change.picked.has_value();
            if (!picked && xoj::form::isSame(change.value, change.field.effective(old ? &*old : nullptr))) {
                continue;  // Changed and changed back
            }
            // A default which changes later applies to who did not choose otherwise
            const bool isDefault = !picked && xoj::form::isSame(change.value, change.field.getDefault());
            const auto result = isDefault ? (settings.remove(id) ? PluginSettings::Result::CHANGED :
                                                                   PluginSettings::Result::UNCHANGED) :
                                            settings.set(id, json::write(change.value).value_or(""));
            if (result == PluginSettings::Result::CHANGED) {
                control.getEvents().noteSetting(entry.plugin, id, "");
            } else if (result != PluginSettings::Result::UNCHANGED) {
                refusal = _("It is too large to be stored");
            }
            if (picked && refusal.empty()) {
                settings.notePicked(id, change.picked->real);
            }
        }
        if (!refusal.empty() && tell) {
            tell(FS(_F("\"{1}\" of {2} was not changed: {3}") % change.field.getLabel() % entry.pluginName % refusal));
        }
    }
}

#endif
