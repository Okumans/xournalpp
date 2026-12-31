/*
 * Xournal++
 *
 * The block "progress": words above a bar, which moves if nobody knows how far it is
 *
 * @license GNU GPLv2 or later
 */

#include <optional>  // for optional
#include <string>    // for string
#include <utility>   // for move

#include "util/raii/GObjectSPtr.h"  // for WidgetSPtr
#include "util/raii/GSourceURef.h"  // for GSourceURef

#include "BlockReader.h"  // for BlockReader
#include "Kinds.h"        // for PROGRESS_BLOCK
#include "Layout.h"       // for STEPS

namespace xoj::blocks {
namespace {

constexpr size_t MAX_LABEL = 200;
constexpr guint PULSE_MS = 150;

class ProgressWidget final: public BlockWidget {
public:
    ProgressWidget():
            box(gtk_box_new(GTK_ORIENTATION_VERTICAL, STEPS[SM].pixels), xoj::util::adopt),
            words(gtk_label_new(nullptr)),
            bar(gtk_progress_bar_new()) {
        gtk_label_set_wrap(GTK_LABEL(words), true);
        gtk_label_set_wrap_mode(GTK_LABEL(words), PANGO_WRAP_WORD_CHAR);
        gtk_widget_add_css_class(words, "blocks-dimmed");
        gtk_widget_add_css_class(words, "blocks-reading");
        gtk_box_append(GTK_BOX(box.get()), words);
        gtk_box_append(GTK_BOX(box.get()), bar);
        // Only while it is on screen
        g_signal_connect(bar, "map",
                         G_CALLBACK(+[](GtkWidget*, gpointer self) { static_cast<ProgressWidget*>(self)->move(); }),
                         this);
        g_signal_connect(bar, "unmap", G_CALLBACK(+[](GtkWidget*, gpointer self) {
                             static_cast<ProgressWidget*>(self)->stop();
                         }),
                         this);
        g_signal_connect(gtk_widget_get_settings(bar), "notify::gtk-enable-animations",
                         G_CALLBACK(+[](GObject*, GParamSpec*, gpointer self) {
                             static_cast<ProgressWidget*>(self)->stop();
                             static_cast<ProgressWidget*>(self)->move();
                         }),
                         this);
    }
    ~ProgressWidget() override {
        g_signal_handlers_disconnect_by_data(gtk_widget_get_settings(bar), this);
        g_signal_handlers_disconnect_by_data(bar, this);
    }
    GtkWidget* widget() const override { return box.get(); }
    void update(const Block& now) override;
    void setAlign(Align align) override {
        gtk_label_set_xalign(GTK_LABEL(words), align == Align::CENTER ? 0.5F : align == Align::END ? 1.0F : 0.0F);
    }

private:
    void move() {
        gboolean animations = true;
        g_object_get(gtk_widget_get_settings(bar), "gtk-enable-animations", &animations, nullptr);
        if (unknown && !pulse && animations && gtk_widget_get_mapped(bar)) {
            g_object_set_data(G_OBJECT(bar), "xoj-moving", bar);  // For tests: a bar does not say that it moves
            pulse = g_timeout_add(
                    PULSE_MS,
                    +[](gpointer self) -> gboolean {
                        GtkWidget* bar = static_cast<ProgressWidget*>(self)->bar;
                        if (!isOutOfSight(bar)) {
                            gtk_progress_bar_pulse(GTK_PROGRESS_BAR(bar));
                        }
                        return G_SOURCE_CONTINUE;
                    },
                    this);
        }
    }
    void stop() {
        pulse.cancel();
        g_object_set_data(G_OBJECT(bar), "xoj-moving", nullptr);
    }
    /// A window which is minimized or covered may stay mapped
    static bool isOutOfSight(GtkWidget* widget) {
        GtkNative* native = gtk_widget_get_native(widget);
        GdkSurface* surface = native ? gtk_native_get_surface(native) : nullptr;
        return surface && GDK_IS_TOPLEVEL(surface) &&
               (gdk_toplevel_get_state(GDK_TOPLEVEL(surface)) &
                (GDK_TOPLEVEL_STATE_MINIMIZED | GDK_TOPLEVEL_STATE_SUSPENDED));
    }

    xoj::util::WidgetSPtr box;
    GtkWidget* words;
    GtkWidget* bar;
    bool unknown = false;
    xoj::util::GSourceURef pulse;
};

class Progress final: public Block {
public:
    Progress(std::string label, std::optional<double> value): label(std::move(label)), value(value) {}
    std::unique_ptr<BlockWidget> makeWidget(BlockHost&, const std::string&,
                                            const std::shared_ptr<BlockState>&) const override {
        return std::make_unique<ProgressWidget>();
    }
    Traits traits() const override {
        Traits traits;
        traits.wantsWidth = traits.fillsWidth = true;
        traits.stepsAfter = 1;
        return traits;
    }

    const std::string label;
    const std::optional<double> value;  ///< From 0 to 1, or nothing if nobody knows
};

void ProgressWidget::update(const Block& now) {
    const auto& progress = static_cast<const Progress&>(now);
    gtk_label_set_text(GTK_LABEL(words), progress.label.c_str());
    gtk_accessible_update_property(GTK_ACCESSIBLE(bar), GTK_ACCESSIBLE_PROPERTY_LABEL, progress.label.c_str(), -1);
    unknown = !progress.value;
    if (progress.value) {
        stop();
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(bar), *progress.value);
    } else {
        move();
    }
}

std::shared_ptr<Block> readProgress(BlockReader& reader) {
    const auto label = reader.source.takeText("label", MAX_LABEL, false);
    const auto value = reader.source.takeNumber("value");
    reader.require(label.has_value(), "a progress needs \"label\"");
    // Also what is not a number, as 0 / 0
    if (value && !(*value >= 0 && *value <= 1)) {
        BlockReader::fail("\"value\" must be a number from 0 to 1");
    }
    return std::make_shared<Progress>(label.value_or(""), value);
}

}  // namespace

const BlockKind PROGRESS_BLOCK = {"progress", readProgress};

}  // namespace xoj::blocks
