/*
 * Xournal++
 *
 * The block of a field of a form: its name, its control and what is wrong with it. One class for all kinds of fields
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>  // for max
#include <span>       // for span
#include <string>     // for string
#include <utility>    // for move
#include <vector>     // for vector

#include "gui/form/FieldRow.h"      // for FieldRow
#include "gui/form/FormItem.h"      // for FormItem
#include "gui/widgets/HeldKeys.h"   // for HeldKeys
#include "util/raii/GObjectSPtr.h"  // for WidgetSPtr

#include "BlockContents.h"  // for FieldState
#include "BlockReader.h"    // for BlockReader
#include "Kinds.h"          // for makeFieldBlock

namespace xoj::blocks {
namespace {

/// Of section 7 of the look: pixels at a text of 100 %
constexpr int BELOW_NAME = 6;
constexpr int BESIDE_NAME = 10;

struct FieldLayout;

/// The fields of one kind which follow each other: all beside their names, or all below
struct Alike {
    std::vector<const FieldLayout*> members;
    /// The least width at which each of them fits beside its name. -1: not asked yet
    int needed = -1;
    guint serial = 0;  ///< Of the text of the first of them when it was asked: the font may be another by now

    void forget() { needed = -1; }
    bool fit(int width);
};

/// What the layout of a field needs to know
struct FieldLayout {
    GtkWidget* name = nullptr;
    GtkWidget* control = nullptr;
    GtkWidget* note = nullptr;  ///< The description
    GtkWidget* message = nullptr;
    bool beside = false;     ///< Whether the control is small enough for that
    bool stretches = false;  ///< Below the name it takes the whole width
    std::shared_ptr<Alike> alike{};
};

constexpr const char* LAYOUT = "xoj-field-layout";

FieldLayout* layoutOf(GtkWidget* box) { return static_cast<FieldLayout*>(g_object_get_data(G_OBJECT(box), LAYOUT)); }

int leastWidth(GtkWidget* widget) {
    int least = 0;
    gtk_widget_measure(widget, GTK_ORIENTATION_HORIZONTAL, -1, &least, nullptr, nullptr, nullptr);
    return least;
}
int naturalWidth(GtkWidget* widget) {
    int natural = 0;
    gtk_widget_measure(widget, GTK_ORIENTATION_HORIZONTAL, -1, nullptr, &natural, nullptr, nullptr);
    return natural;
}
int heightOf(GtkWidget* widget, int width) {
    int height = 0;
    gtk_widget_measure(widget, GTK_ORIENTATION_VERTICAL, width, nullptr, &height, nullptr, nullptr);
    return height;
}
/// A word is not broken beside a control
int longestWord(GtkWidget* label) {
    const std::string text = gtk_label_get_text(GTK_LABEL(label));
    PangoLayout* layout = gtk_widget_create_pango_layout(label, nullptr);
    int longest = 0;
    for (size_t from = 0; from < text.size();) {
        size_t end = text.find(' ', from);
        end = end == std::string::npos ? text.size() : end;
        pango_layout_set_text(layout, text.c_str() + from, static_cast<int>(end - from));
        int width = 0;
        pango_layout_get_pixel_size(layout, &width, nullptr);
        longest = std::max(longest, width);
        from = end + 1;
    }
    g_object_unref(layout);
    return longest;
}
int widthBeside(const FieldLayout& field) {
    return longestWord(field.name) + BESIDE_NAME + naturalWidth(field.control);
}

bool Alike::fit(int width) {
    if (members.empty()) {
        return true;
    }
    const guint now = pango_context_get_serial(gtk_widget_get_pango_context(members.front()->name));
    if (needed < 0 || now != serial) {
        serial = now;
        needed = 0;
        for (const FieldLayout* member: members) {
            needed = std::max(needed, widthBeside(*member));
        }
    }
    return needed <= width;
}

bool standsBeside(GtkWidget* box, int width) {
    const FieldLayout& field = *layoutOf(box);
    if (!field.beside || width < 0) {
        return field.beside;
    }
    return field.alike ? field.alike->fit(width) : widthBeside(field) <= width;
}

/// Name, control and what is below them, for this width. @param place given to each, or nullptr
int arrange(GtkWidget* box, int width, const std::function<void(GtkWidget*, int x, int y, int w, int h)>* place) {
    const FieldLayout& field = *layoutOf(box);
    int y = 0;
    if (standsBeside(box, width)) {
        const int control = std::min(naturalWidth(field.control), width);
        const int name = std::max(leastWidth(field.name), width - control - BESIDE_NAME);
        const int nameHigh = heightOf(field.name, name);
        const int controlHigh = heightOf(field.control, control);
        y = std::max(nameHigh, controlHigh);
        if (place) {
            (*place)(field.name, 0, (y - nameHigh) / 2, name, nameHigh);
            (*place)(field.control, width - control, (y - controlHigh) / 2, control, controlHigh);
        }
    } else {
        const int nameHigh = heightOf(field.name, std::max(width, leastWidth(field.name)));
        const int control = std::max(leastWidth(field.control),
                                     field.stretches ? width : std::min(naturalWidth(field.control), width));
        const int controlHigh = heightOf(field.control, control);
        if (place) {
            (*place)(field.name, 0, 0, std::max(width, leastWidth(field.name)), nameHigh);
            (*place)(field.control, 0, nameHigh + BELOW_NAME, control, controlHigh);
        }
        y = nameHigh + BELOW_NAME + controlHigh;
    }
    for (GtkWidget* below: {field.note, field.message}) {
        if (below && gtk_widget_get_visible(below)) {
            const int high = heightOf(below, std::max(width, leastWidth(below)));
            y += BELOW_NAME;
            if (place) {
                (*place)(below, 0, y, width, high);
            }
            y += high;
        }
    }
    return y;
}

void measureField(GtkWidget* box, GtkOrientation orientation, int forSize, int* least, int* natural, int* leastBaseline,
                  int* naturalBaseline) {
    const FieldLayout& field = *layoutOf(box);
    *leastBaseline = *naturalBaseline = -1;
    if (orientation == GTK_ORIENTATION_HORIZONTAL) {
        *least = std::max(leastWidth(field.name), leastWidth(field.control));
        *natural = field.beside ? naturalWidth(field.name) + BESIDE_NAME + naturalWidth(field.control) :
                                  std::max(naturalWidth(field.name), naturalWidth(field.control));
        *natural = std::max(*natural, *least);
        return;
    }
    *least = *natural = arrange(box, forSize < 0 ? G_MAXINT / 2 : forSize, nullptr);
}

void allocateField(GtkWidget* box, int width, int, int) {
    const bool turned = gtk_widget_get_direction(box) == GTK_TEXT_DIR_RTL;
    const std::function<void(GtkWidget*, int, int, int, int)> place = [&](GtkWidget* child, int x, int y, int w,
                                                                          int h) {
        const GtkAllocation at{turned ? width - x - w : x, y, w, h};
        gtk_widget_size_allocate(child, &at, -1);
    };
    arrange(box, width, &place);
}

GtkWidget* newText(const char* css) {
    GtkWidget* label = gtk_label_new(nullptr);
    gtk_label_set_wrap(GTK_LABEL(label), true);
    gtk_label_set_wrap_mode(GTK_LABEL(label), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_widget_add_css_class(label, "blocks-reading");
    if (css) {
        gtk_widget_add_css_class(label, css);
    }
    return label;
}

class FieldWidget;

class FieldBlock final: public Block {
public:
    FieldBlock(FieldPart part, bool enabled): part(std::move(part)), enabled(enabled) {}
    std::unique_ptr<BlockWidget> makeWidget(BlockHost& host, const std::string& key,
                                            const std::shared_ptr<BlockState>& state) const override;
    Traits traits() const override {
        Traits traits;
        traits.wantsWidth = traits.fillsWidth = true;
        return traits;
    }
    const FieldPart* field() const override { return &part; }
    std::shared_ptr<BlockState> makeState() const override { return std::make_shared<FieldState>(); }
    void updateState(BlockState& given) const override {
        static_cast<FieldState&>(given).contentSet(*part.spec.field, part.store ? &part.stored : nullptr);
    }

    const FieldPart part;
    const bool enabled;
};

class FieldWidget final: public BlockWidget {
public:
    FieldWidget(BlockHost& host, std::string key, std::shared_ptr<FieldState> state, const FieldBlock& block):
            box(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), xoj::util::adopt),
            host(host),
            key(std::move(key)),
            state(std::move(state)),
            control(block.part.control),
            seen(this->state->getRevision()) {
        const form::Field& field = *block.part.spec.field;
        std::unique_ptr<form::FieldRow> row = field.makeCompact();
        layout.beside = row->standsBeside();
        layout.name = newText(nullptr);
        layout.control = row->getWidget();
        layout.note = newText("blocks-dimmed");
        gtk_widget_add_css_class(layout.note, "blocks-sm");
        row->show(this->state->getValue());
        formItem = std::make_unique<form::FormItem>(
                block.part.spec, std::move(row), this->state->getMemory(), [this]() { return this->host.values(); },
                form::FormItem::Listener{[this]() { changed(); },
                                         [this]() { entered(); },
                                         {},
                                         [this]() { return runs; },
                                         [this]() { this->host.userLeft(this->key); }});
        layout.message = formItem->getMessage();
        gtk_widget_add_css_class(layout.message, "blocks-reading");
        // A choice and a switch are as wide as they are
        layout.stretches = !layout.beside || GTK_IS_SPIN_BUTTON(layout.control);
        g_object_set_data(G_OBJECT(box.get()), LAYOUT, &layout);
        gtk_widget_set_layout_manager(box.get(), gtk_custom_layout_new(
                                                         +[](GtkWidget*) { return GTK_SIZE_REQUEST_HEIGHT_FOR_WIDTH; },
                                                         measureField, allocateField));
        for (GtkWidget* child: {layout.name, layout.control, layout.note, layout.message}) {
            gtk_box_append(GTK_BOX(box.get()), child);
        }
        gtk_widget_add_css_class(box.get(), "blocks-field");
        gtk_label_set_mnemonic_widget(GTK_LABEL(layout.name), formItem->getRow().getControl());
    }
    ~FieldWidget() override {
        if (layout.alike) {
            layout.alike->members.clear();  // Its widgets are grouped anew, or go too
        }
        formItem.reset();
        g_object_set_data(G_OBJECT(box.get()), LAYOUT, nullptr);
        gtk_widget_set_layout_manager(box.get(), nullptr);
    }

    GtkWidget* widget() const override { return box.get(); }
    bool takesKeyboard() const override { return true; }
    form::FormItem* item() override { return formItem.get(); }
    bool fits(const Block& now) const override {
        // Another control for other options
        return static_cast<const FieldBlock&>(now).part.control == control;
    }
    void update(const Block& now) override;
    void refresh() override;
    bool isBusy() const override { return formItem->getRow().isBusy(); }
    void forgetLayout() override {
        if (layout.alike) {
            layout.alike->forget();
        }
    }
    std::optional<std::string> takeUnfinished() override { return formItem->getRow().takeUnfinished(); }
    void resume(const std::string& unfinished) override { formItem->getRow().resume(unfinished); }
    void shareLayout(std::span<BlockWidget* const> run) override;
    std::function<bool()> keepKeyboard(GtkWidget* of) override {
        auto giveBack = formItem->getRow().keepKeyboard(of);
        return [this, giveBack = std::move(giveBack)]() {
            const bool given = giveBack();
            formItem->cancelCheck();  // The user has not left the field
            return given;
        };
    }

private:
    void changed() {
        form::FieldRow& row = formItem->getRow();
        host.userChanged(key, row.getValue(), row.getPicked());
        host.recheckFields();
        formItem->showMemory();  // Storing may have something to say
    }
    /// Enter: a key which is only held presses nothing further
    void entered() {
        if (!runs || xoj::gui::HeldKeys::isRepeat(box.get(), GDK_KEY_Return) ||
            xoj::gui::HeldKeys::isRepeat(box.get(), GDK_KEY_KP_Enter)) {
            return;
        }
        host.activate(key);
    }

    xoj::util::WidgetSPtr box;
    BlockHost& host;
    const std::string key;
    const std::shared_ptr<FieldState> state;
    const std::string control;
    unsigned seen;  ///< Of the state
    bool runs = false;
    FieldLayout layout;
    std::unique_ptr<form::FormItem> formItem;
};

std::unique_ptr<BlockWidget> FieldBlock::makeWidget(BlockHost& host, const std::string& key,
                                                    const std::shared_ptr<BlockState>& state) const {
    return std::make_unique<FieldWidget>(host, key, std::static_pointer_cast<FieldState>(state), *this);
}

void FieldWidget::update(const Block& now) {
    const auto& block = static_cast<const FieldBlock&>(now);
    const form::Field& field = *block.part.spec.field;
    formItem->setSpec(block.part.spec);
    runs = block.part.run != nullptr;
    form::FieldRow& row = formItem->getRow();
    row.adopt(field);
    gtk_label_set_text(GTK_LABEL(layout.name), field.getLabel().c_str());
    gtk_accessible_update_property(GTK_ACCESSIBLE(row.getControl()), GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   field.getLabel().c_str(), -1);
    const std::string& description = field.getDescription();
    gtk_label_set_text(GTK_LABEL(layout.note), description.c_str());
    gtk_widget_set_visible(layout.note, !description.empty());
    row.describeControl(description);
    gtk_widget_set_sensitive(box.get(), block.enabled);
    refresh();
    if (layout.alike) {
        layout.alike->forget();
    }
    gtk_widget_queue_resize(box.get());
}

void FieldWidget::refresh() {
    // Only what came from elsewhere goes over what is in the control: what the user types stays
    form::FieldRow& row = formItem->getRow();
    if (seen != state->getRevision()) {
        formItem->cancelCheck();  // What the user had left there is gone
    }
    if (seen != state->getRevision() || !form::isSame(row.getValue(), state->getValue())) {
        seen = state->getRevision();
        row.show(state->getValue());
    }
    formItem->showMemory();
}

void FieldWidget::shareLayout(std::span<BlockWidget* const> run) {
    auto alike = std::make_shared<Alike>();
    for (BlockWidget* widget: run) {
        FieldLayout& of = static_cast<FieldWidget*>(widget)->layout;  // Of one kind with this one
        alike->members.push_back(&of);
        of.alike = alike;
    }
}

}  // namespace

std::shared_ptr<Block> readFieldBlock(BlockReader& reader) {
    constexpr size_t MAX_LABEL = 200;
    constexpr size_t MAX_DESCRIPTION = 1000;
    BlockSource& source = reader.source;
    FieldPart part;
    part.spec.check = source.takeCheck("check");
    part.run = source.takeAction("run");
    part.change = source.takeAction("change");
    part.picked = source.pickedFiles();
    const bool enabled = source.takeBool("enabled").value_or(true);
    const auto label = source.takeText("label", MAX_LABEL, false);
    const auto description = source.takeText("description", MAX_DESCRIPTION, true);
    json::Object options = source.takeRest();
    if (!reader.hasOwnId) {
        BlockReader::fail(reader.kind == form::TEXT_FIELD.name ?
                                  "\"text\" is a field in which the user types and needs an \"id\"; a text to read "
                                  "is a \"label\"" :
                                  "a " + reader.kind + " needs an \"id\"");
    }
    form::put(options, "kind", {reader.kind});
    form::put(options, "id", {reader.id});
    // What the control is made of: all but the words and the first value
    json::Object control;
    for (const auto& member: options) {
        if (member.name != "default" && member.name != "shortLabel") {
            control.push_back(member);
        }
    }
    part.control = json::write({control}).value_or("");
    if (label) {
        form::put(options, "label", {*label});
    }
    if (description) {
        form::put(options, "description", {*description});
    }
    part.spec.field = form::readField(std::move(options));
    if (part.run && !part.spec.field->hasEnter()) {
        BlockReader::fail("a " + reader.kind + " has no option \"run\"");
    }
    return std::make_shared<FieldBlock>(std::move(part), enabled);
}

std::shared_ptr<Block> makeFieldBlock(FieldPart part, bool enabled) {
    return std::make_shared<FieldBlock>(std::move(part), enabled);
}

}  // namespace xoj::blocks
