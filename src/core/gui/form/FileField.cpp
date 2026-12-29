#include <algorithm>  // for any_of
#include <optional>   // for optional
#include <string>     // for string
#include <utility>    // for move
#include <vector>     // for vector

#include <adwaita.h>

#include "util/StringUtils.h"  // for char_cast
#include "util/i18n.h"         // for _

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

GtkWidget* makeButton(const char* icon, const char* tooltip) {
    GtkWidget* button = gtk_button_new_from_icon_name(icon);
    gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
    gtk_widget_set_tooltip_text(button, tooltip);
    gtk_widget_add_css_class(button, "flat");
    return button;
}

class FileRow final: public FieldRow {
public:
    FileRow(const Field& field, const FileOptions& options):
            FieldRow(adw_action_row_new()),
            options(options),
            label(field.getLabel()),
            description(field.getDescription()),
            defaultValue(field.getDefault()) {
        describe(field);
        const bool folder = options.mode == PathMode::FOLDER;
        reset = makeButton("edit-undo-symbolic", _("Restore the default"));
        GtkWidget* choose = makeButton(folder ? "folder-open-symbolic" : "document-open-symbolic",
                                       folder ? _("Choose a folder") : _("Choose a file"));
        auto* row = ADW_ACTION_ROW(getWidget());
        adw_action_row_add_suffix(row, reset);
        adw_action_row_add_suffix(row, choose);
        adw_action_row_set_activatable_widget(row, choose);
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
        std::string name = options.mode == PathMode::FOLDER ? _("No folder chosen") : _("No file chosen");
        if (!path.empty()) {
            name = char_cast(toPath(path).filename().u8string().c_str());
            name = name.empty() ? path : name;  // "/"
        }
        const std::string subtitle = description.empty() ? name : description + "\n" + name;
        adw_action_row_set_subtitle(ADW_ACTION_ROW(getWidget()), subtitle.c_str());
        gtk_widget_set_tooltip_text(getWidget(), path.empty() ? nullptr : path.c_str());
        gtk_accessible_update_property(GTK_ACCESSIBLE(getControl()), GTK_ACCESSIBLE_PROPERTY_DESCRIPTION, name.c_str(),
                                       -1);
        gtk_widget_set_visible(reset, !isSame(current, defaultValue));
    }

    void choose() {
        GtkRoot* root = gtk_widget_get_root(getWidget());
        chooser.ask(GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : nullptr,
                    {options.mode, label, options.patterns, toPath(pathOf(current))}, [this](const fs::path& path) {
                        const std::string text = char_cast(path.u8string().c_str());
                        if (text.empty()) {
                            refuse(_("Only files on this computer can be used"));
                        } else if (!json::isUtf8(text)) {
                            refuse(_("The name of this file has characters which cannot be stored. Rename it first"));
                        } else {
                            current = json::Value{text};
                            picked.reset();
                            std::error_code error;
                            if (fs::path real = fs::canonical(path, error); !error && options.mode == PathMode::OPEN) {
                                picked = PickedFile{text, std::move(real)};
                            }
                            update();
                            onChanged();
                        }
                    });
    }

    FileOptions options;
    std::string label;
    std::string description;
    json::Value defaultValue;
    json::Value current;
    std::optional<PickedFile> picked;
    GtkWidget* reset;
    PathChooser chooser;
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
    std::unique_ptr<FieldRow> makeRow() const override { return std::make_unique<FileRow>(*this, options); }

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
