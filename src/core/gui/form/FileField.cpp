#include <algorithm>   // for any_of
#include <functional>  // for function
#include <optional>    // for optional
#include <string>      // for string
#include <utility>     // for move
#include <vector>      // for vector

#include <adwaita.h>

#include "util/GtkUtil.h"      // for setAccessibleNameAndValue
#include "util/StringUtils.h"  // for char_cast
#include "util/i18n.h"         // for _

#include "BarControl.h"
#include "Field.h"
#include "FieldRow.h"
#include "PathChooser.h"

namespace xoj::form {
namespace {

struct FileOptions {
    PathMode mode = PathMode::OPEN;
    std::vector<std::string> patterns;
    bool required = false;
};

/// "" for none
std::string pathOf(const json::Value& value) {
    const auto* text = std::get_if<std::string>(&value.data);
    return text ? *text : "";
}

fs::path toPath(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }

/// What is shown for it
std::string nameOf(const std::string& path, PathMode mode) {
    if (path.empty()) {
        return mode == PathMode::FOLDER ? _("No folder chosen") : _("No file chosen");
    }
    const std::string name = char_cast(toPath(path).filename().u8string().c_str());
    return name.empty() ? path : name;  // "/"
}

struct FileAnswer {
    std::function<void(json::Value, std::optional<PickedFile>)> chosen;
    std::function<void(std::string)> refused;  ///< Why this one cannot be used
};

/// Opens the window in which the user picks it: the only way to a PickedFile
void askForFile(PathChooser& chooser, GtkWidget* from, const FileOptions& options, const std::string& title,
                const json::Value& current, FileAnswer answer) {
    GtkRoot* root = gtk_widget_get_root(from);
    chooser.ask(
            GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : nullptr,
            {options.mode, title, options.patterns, toPath(pathOf(current))},
            [answer = std::move(answer), mode = options.mode](const fs::path& path) {
                const std::string text = char_cast(path.u8string().c_str());
                if (text.empty()) {
                    answer.refused(_("Only files on this computer can be used"));
                } else if (!json::isUtf8(text)) {
                    answer.refused(_("The name of this file has characters which cannot be stored. Rename it first"));
                } else {
                    std::optional<PickedFile> picked;
                    std::error_code error;
                    if (fs::path real = fs::canonical(path, error); !error && mode == PathMode::OPEN) {
                        picked = PickedFile{text, std::move(real)};
                    }
                    answer.chosen({text}, std::move(picked));
                }
            });
}

GtkWidget* makeButton(const char* icon, const char* tooltip) {
    GtkWidget* button = gtk_button_new_from_icon_name(icon);
    gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
    gtk_widget_set_tooltip_text(button, tooltip);
    gtk_widget_add_css_class(button, "flat");
    return button;
}

/// In a row of the Preferences, or alone: a button with the name of the file
class FileRow final: public FieldRow {
public:
    FileRow(const Field& field, const FileOptions& options, bool alone):
            FieldRow(alone ? gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4) : adw_action_row_new()),
            alone(alone),
            options(options),
            label(field.getLabel()),
            description(field.getDescription()),
            defaultValue(field.getDefault()) {
        const bool folder = options.mode == PathMode::FOLDER;
        const char* asked = folder ? _("Choose a folder") : _("Choose a file");
        reset = makeButton("edit-undo-symbolic", _("Restore the default"));
        GtkWidget* choose = nullptr;
        if (alone) {
            choose = gtk_button_new();
            chosen = gtk_label_new(nullptr);
            gtk_label_set_ellipsize(GTK_LABEL(chosen), PANGO_ELLIPSIZE_MIDDLE);
            gtk_button_set_child(GTK_BUTTON(choose), chosen);
            gtk_widget_set_hexpand(choose, true);
            gtk_box_append(GTK_BOX(getWidget()), choose);
            gtk_box_append(GTK_BOX(getWidget()), reset);
        } else {
            describe(field);
            choose = makeButton(folder ? "folder-open-symbolic" : "document-open-symbolic", asked);
            auto* row = ADW_ACTION_ROW(getWidget());
            adw_action_row_add_suffix(row, reset);
            adw_action_row_add_suffix(row, choose);
            adw_action_row_set_activatable_widget(row, choose);
        }
        setControl(choose, label);
        listen(choose, +[](FileRow* self) { self->choose(); });
        listen(
                reset, +[](FileRow* self) {
                    gtk_widget_grab_focus(self->getControl());  // This button goes away
                    self->current = self->defaultValue;
                    self->picked.reset();
                    self->update();
                    self->onChanged();
                });
    }

    bool isBusy() const override { return chooser.isAsking(); }
    void adopt(const Field& field) override {
        label = field.getLabel();
        description = field.getDescription();
        defaultValue = field.getDefault();
        update();
    }

private:
    void listen(GtkWidget* button, void (*fn)(FileRow*)) {
        watch(button);
        g_signal_connect_swapped(button, "clicked", G_CALLBACK(fn), this);
    }

    void display(const json::Value& value) override {
        current = value;
        picked.reset();
        update();
    }
    const PickedFile* getPicked() const override { return picked ? &*picked : nullptr; }
    json::Value read() const override { return current; }

    void update() {
        const std::string path = pathOf(current);
        const std::string name = nameOf(path, options.mode);
        if (alone) {
            const char* asked = options.mode == PathMode::FOLDER ? _("Choose a folder") : _("Choose a file");
            gtk_label_set_text(GTK_LABEL(chosen), path.empty() ? asked : name.c_str());
        } else {
            const std::string subtitle = description.empty() ? name : description + "\n" + name;
            adw_action_row_set_subtitle(ADW_ACTION_ROW(getWidget()), subtitle.c_str());
        }
        gtk_widget_set_tooltip_text(getWidget(), path.empty() ? nullptr : path.c_str());
        sayValue(name);
        gtk_widget_set_visible(reset, !isSame(current, defaultValue));
    }

    void choose() {
        askForFile(chooser, getWidget(), options, label, current,
                   {[this](json::Value value, std::optional<PickedFile> file) {
                        current = std::move(value);
                        picked = std::move(file);
                        update();
                        onChanged();
                    },
                    [this](std::string why) { refuse(std::move(why)); }});
    }

    bool alone;
    GtkWidget* chosen = nullptr;  ///< The text on the button, if the row is alone
    FileOptions options;
    std::string label;
    std::string description;
    json::Value defaultValue;
    json::Value current;
    std::optional<PickedFile> picked;
    GtkWidget* reset;
    PathChooser chooser;
};

class FileInBar final: public BarControl {
public:
    FileInBar(BarHost& host, const Field& field, const FileOptions& options):
            BarControl(host), field(field), options(options) {
        GtkWidget* content = newMenuContent(field);
        const auto menu = host.newMenu(content);
        widget = menu.button;
        label = newCutLabel();
        gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_MIDDLE);
        gtk_menu_button_set_child(GTK_MENU_BUTTON(widget), label);
        const auto add = [&](const char* text, std::function<void()> fn) {
            GtkWidget* button = gtk_button_new_with_label(text);
            gtk_widget_add_css_class(button, "style-bar-action-btn");
            gtk_widget_set_focus_on_click(button, false);
            gtk_box_append(GTK_BOX(content), button);
            host.on(button, "clicked", [popover = menu.popover, fn = std::move(fn)]() {
                gtk_popover_popdown(popover);
                fn();
            });
            return button;
        };
        add(_("Choose…"), [this]() { choose(); });
        reset = add(_("Restore the default"), [this]() { this->host.choose(this->field.getDefault()); });
    }
    void show(const json::Value& value) override {
        shown = value;
        const std::string path = pathOf(value);
        const std::string name = nameOf(path, options.mode);
        gtk_label_set_text(GTK_LABEL(label), name.c_str());
        xoj::util::gtk::setAccessibleNameAndValue(widget, field.getLabel(), name);
        gtk_widget_set_tooltip_text(widget, (tooltipOf(field) + (path.empty() ? "" : "\n" + path)).c_str());
        gtk_widget_set_visible(reset, !isSame(value, field.getDefault()));
    }

private:
    void choose() {
        askForFile(chooser, widget, options, field.getLabel(), shown,
                   {[this](const json::Value& value, const std::optional<PickedFile>& picked) {
                        host.choose(value, picked ? &*picked : nullptr);
                    },
                    [this](const std::string& why) { host.tell(why); }});
    }

    const Field& field;
    FileOptions options;
    GtkWidget* label;
    GtkWidget* reset;
    json::Value shown;
    PathChooser chooser;  ///< Closes its window with this object
};

class FileField final: public Field {
public:
    explicit FileField(FileOptions options): options(std::move(options)) {}

    std::optional<json::Value> accept(const json::Value& value) const override {
        const auto* none = std::get_if<bool>(&value.data);
        const bool fits = (none && !*none) || !pathOf(value).empty();
        return fits ? std::optional(value) : std::nullopt;
    }
    std::string describeValues() const override {
        return options.mode == PathMode::FOLDER ? "the path of a folder, or false" : "the path of a file, or false";
    }
    std::string refusal(const json::Value& value) const override {
        if (!options.required || !pathOf(value).empty()) {
            return "";
        }
        return options.mode == PathMode::FOLDER ? _("Choose a folder") : _("Choose a file");
    }
    bool isFileToRead() const override { return options.mode == PathMode::OPEN; }
    std::unique_ptr<FieldRow> makeRow() const override { return std::make_unique<FileRow>(*this, options, false); }
    std::unique_ptr<FieldRow> makeCompact() const override { return std::make_unique<FileRow>(*this, options, true); }
    std::unique_ptr<BarControl> makeBarControl(BarHost& host) const override {
        return std::make_unique<FileInBar>(host, *this, options);
    }

private:
    FileOptions options;
};

std::unique_ptr<Field> readFileField(FieldOptions& given) {
    FileOptions options;
    options.required = given.takeBool("required", false);
    const std::string mode = given.takeText("mode");
    if (mode == "save") {
        options.mode = PathMode::SAVE;
    } else if (mode == "folder") {
        options.mode = PathMode::FOLDER;
    } else if (!mode.empty() && mode != "open") {
        throw FormError("\"mode\" must be \"open\", \"save\" or \"folder\"");
    }
    if (const auto filter = given.take("filter")) {
        const auto* list = std::get_if<json::Array>(&filter->data);
        for (const json::Value& pattern: list ? *list : json::Array()) {
            options.patterns.push_back(pathOf(pattern));
        }
        const auto isEmpty = [](const std::string& pattern) { return pattern.empty(); };
        if (options.patterns.empty() || std::any_of(options.patterns.begin(), options.patterns.end(), isEmpty)) {
            throw FormError("\"filter\" must be a list such as { \"*.png\", \"*.jpg\" }");
        }
        if (options.mode == PathMode::FOLDER) {
            throw FormError("a field for a folder has no \"filter\"");
        }
    }
    return std::make_unique<FileField>(std::move(options));
}

}  // namespace

const FieldKind FILE_FIELD = {"file", readFileField, [](const Field&) { return json::Value{false}; }};

}  // namespace xoj::form
