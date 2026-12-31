/*
 * Xournal++
 *
 * The block "button"
 *
 * @license GNU GPLv2 or later
 */

#include <string>   // for string
#include <utility>  // for move

#include "gui/toolbarMenubar/ToolbarIcon.h"  // for newToolbarIcon
#include "util/GtkUtil.h"                    // for setAccessibleLabel
#include "util/raii/CStringWrapper.h"        // for OwnedCString
#include "util/raii/GObjectSPtr.h"           // for WidgetSPtr

#include "BlockReader.h"  // for BlockReader
#include "Kinds.h"        // for BUTTON_BLOCK

namespace xoj::blocks {
namespace {

constexpr int ICON_SIZE = 16;
constexpr size_t MAX_LABEL = 200;
constexpr size_t MAX_DESCRIPTION = 1000;
/// A button which has just appeared takes no click: the click may be the second of a double click on what it replaced
constexpr gint64 NEW_FOR = 300 * G_TIME_SPAN_MILLISECOND;

struct ButtonStyle {
    const char* name;
    const char* css;
};
constexpr ButtonStyle STYLES[] = {{"primary", "suggested-action"}, {"danger", "destructive-action"}};

struct ButtonLook {
    std::string label;
    std::string description;
    std::string icon;
    const ButtonStyle* style = nullptr;
    bool enabled = true;
    guint key = 0;  ///< As Block::shortcut()
    bool needsValid = false;

    bool operator==(const ButtonLook&) const = default;
};

class ButtonWidget final: public BlockWidget {
public:
    ButtonWidget(BlockHost& host, std::string key):
            button(gtk_button_new(), xoj::util::adopt),
            host(host),
            key(std::move(key)),
            madeAt(g_get_monotonic_time()) {
        gtk_widget_add_css_class(button.get(), "blocks-button");
        g_signal_connect(button.get(), "clicked", G_CALLBACK(+[](GtkButton*, gpointer d) {
                             auto* self = static_cast<ButtonWidget*>(d);
                             if (g_get_monotonic_time() - self->madeAt >= NEW_FOR) {
                                 self->host.activate(self->key);
                             }
                         }),
                         this);
    }
    ~ButtonWidget() override { g_signal_handlers_disconnect_by_data(button.get(), this); }
    GtkWidget* widget() const override { return button.get(); }
    bool takesKeyboard() const override { return true; }
    void update(const Block& now) override;

private:
    void show(const ButtonLook& look);

    xoj::util::WidgetSPtr button;
    BlockHost& host;
    const std::string key;
    gint64 madeAt;  ///< Since when it is what it is
    ButtonLook shown;
    bool made = false;
};

class Button final: public Block {
public:
    std::unique_ptr<BlockWidget> makeWidget(BlockHost& host, const std::string& key,
                                            const std::shared_ptr<BlockState>&) const override {
        return std::make_unique<ButtonWidget>(host, key);
    }
    Traits traits() const override {
        Traits traits;
        traits.isAction = traits.keepsHeight = true;
        traits.stepsAbove = 1;
        return traits;
    }
    const Action* action() const override { return look.enabled ? run.get() : nullptr; }
    guint shortcut() const override { return look.key; }
    bool needsValid() const override { return look.needsValid; }

    ButtonLook look;
    std::shared_ptr<const Action> run;
};

void ButtonWidget::update(const Block& now) {
    const ButtonLook& look = static_cast<const Button&>(now).look;
    // Without an id, other words are another button in the same place: it too takes no click at once
    if (made && look.label != shown.label && !now.hasOwnId) {
        madeAt = g_get_monotonic_time();
    }
    if (!made || !(look == shown)) {
        show(look);
        shown = look;
        made = true;
    }
}

void ButtonWidget::show(const ButtonLook& look) {
    GtkButton* b = GTK_BUTTON(button.get());
    if (look.icon.empty()) {
        GtkWidget* text = gtk_label_new(look.label.c_str());
        gtk_label_set_wrap(GTK_LABEL(text), true);
        gtk_label_set_wrap_mode(GTK_LABEL(text), PANGO_WRAP_WORD_CHAR);
        gtk_label_set_justify(GTK_LABEL(text), GTK_JUSTIFY_CENTER);
        gtk_button_set_child(b, text);
    } else {
        GtkWidget* icon = xoj::toolbar::newToolbarIcon(look.icon.c_str());
        gtk_image_set_pixel_size(GTK_IMAGE(icon), ICON_SIZE);
        gtk_button_set_child(b, icon);
    }
    // An icon alone does not say what it does
    std::string tooltip = !look.description.empty() ? look.description : look.icon.empty() ? "" : look.label;
    if (look.key) {
        const xoj::util::OwnedCString name = xoj::util::OwnedCString::assumeOwnership(
                gtk_accelerator_get_label(look.key, static_cast<GdkModifierType>(0)));
        tooltip = (tooltip.empty() ? look.label : tooltip) + " (" + name.get() + ")";
        gtk_accessible_update_property(GTK_ACCESSIBLE(button.get()), GTK_ACCESSIBLE_PROPERTY_KEY_SHORTCUTS, name.get(),
                                       -1);
    } else {
        gtk_accessible_reset_property(GTK_ACCESSIBLE(button.get()), GTK_ACCESSIBLE_PROPERTY_KEY_SHORTCUTS);
    }
    gtk_widget_set_tooltip_text(button.get(), tooltip.empty() ? nullptr : tooltip.c_str());
    xoj::util::gtk::setAccessibleLabel(button.get(), look.label.c_str());
    for (const ButtonStyle& style: STYLES) {
        if (look.style == &style) {
            gtk_widget_add_css_class(button.get(), style.css);
        } else {
            gtk_widget_remove_css_class(button.get(), style.css);
        }
    }
    gtk_widget_set_sensitive(button.get(), look.enabled);
}

/// "space", a letter or a digit, the letters small. @throw form::FormError
guint readKey(BlockReader& reader) {
    const auto given = reader.source.takeString("key");
    if (!given) {
        return 0;
    }
    const bool space = *given == "space";
    if (!space && (given->size() != 1 || !g_ascii_isalnum((*given)[0]))) {
        BlockReader::fail("key = \"" + BlockReader::shortened(*given) + "\": use a letter, a digit or \"space\"");
    }
    const guint key = space ? GDK_KEY_space : static_cast<guint>(g_ascii_tolower((*given)[0]));
    if (!reader.totals.keys.insert(std::string(1, static_cast<char>(key))).second) {
        BlockReader::fail("there is another button with the key \"" + *given + "\"");
    }
    return key;
}

std::shared_ptr<Block> readButton(BlockReader& reader) {
    auto button = std::make_shared<Button>();
    BlockSource& source = reader.source;
    const auto label = source.takeText("label", MAX_LABEL, false);
    reader.require(label.has_value(), "a button needs \"label\"");
    button->look.label = label.value_or("");
    button->run = source.takeAction("run");
    reader.require(button->run != nullptr, "a button needs \"run\"");
    button->look.description = source.takeText("description", MAX_DESCRIPTION, true).value_or("");
    button->look.icon = source.takeIcon("icon").value_or("");
    button->look.style = reader.takeName("style", STYLES);
    button->look.enabled = source.takeBool("enabled").value_or(true);
    button->look.key = readKey(reader);
    button->look.needsValid = source.takeBool("needsValid").value_or(false);
    return button;
}

}  // namespace

const BlockKind BUTTON_BLOCK = {"button", readButton};

}  // namespace xoj::blocks
