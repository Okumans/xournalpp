#include "StyleRowBox.h"

#include <algorithm>  // for find, find_if, max
#include <cmath>      // for abs, lround
#include <cstddef>    // for size_t
#include <utility>    // for move
#include <vector>     // for vector

#include <adwaita.h>  // for AdwAnimation, adw_timed_animation_new, adw_get_enable_animations

#include "control/stylebar/StyleBarModel.h"  // for fittingGroupCount

namespace {

struct Slot {
    GtkWidget* separator;  ///< Left of the group; nullptr for the first one
    GtkWidget* group;
};

struct RowData {
    std::vector<Slot> slots;
    GtkWidget* moreSeparator = nullptr;
    GtkWidget* more = nullptr;
    std::function<void()> overflowChanged;
    std::vector<GtkWidget*> overflow;
    bool animActive = false;
    double animFromWidth = 0.0;
    double animProgress = 0.0;
    AdwAnimation* widthAnim = nullptr;
    gulong animDoneId = 0;
};

GtkWidget* newSeparator() {
    GtkWidget* s = gtk_separator_new(GTK_ORIENTATION_VERTICAL);
    gtk_widget_add_css_class(s, "style-bar-separator");
    return s;
}

int naturalWidth(GtkWidget* w) {
    int nat = 0;
    gtk_widget_measure(w, GTK_ORIENTATION_HORIZONTAL, -1, nullptr, &nat, nullptr, nullptr);
    return nat;
}

int contentNaturalWidth(const RowData* d) {
    int moreNat = 0;
    if (d->more && gtk_widget_get_visible(d->more)) {
        gtk_widget_measure(d->more, GTK_ORIENTATION_HORIZONTAL, -1, nullptr, &moreNat, nullptr, nullptr);
    }
    int total = 0;
    bool first = true;
    for (const Slot& s: d->slots) {
        if (!gtk_widget_get_visible(s.group)) {
            continue;
        }
        if (!first && s.separator) {
            total += naturalWidth(s.separator);
        }
        total += naturalWidth(s.group);
        first = false;
    }
    return std::max(total, moreNat);
}

double currentAnimatedWidth(const RowData* d) {
    return d->animFromWidth + (static_cast<double>(contentNaturalWidth(d)) - d->animFromWidth) * d->animProgress;
}

void clearWidthAnimation(RowData* d) {
    if (!d) {
        return;
    }
    if (d->widthAnim && d->animDoneId != 0) {
        g_signal_handler_disconnect(d->widthAnim, d->animDoneId);
        d->animDoneId = 0;
    }
    if (d->widthAnim) {
        adw_animation_pause(d->widthAnim);
        g_clear_object(&d->widthAnim);
    }
}

}  // namespace

struct _XojStyleRowBox {
    GtkWidget parent_instance;
    RowData* d;
};

G_DEFINE_TYPE(XojStyleRowBox, xoj_style_row_box, GTK_TYPE_WIDGET)

static void xoj_style_row_box_measure(GtkWidget* widget, GtkOrientation orientation, int /*forSize*/, int* minimum,
                                      int* natural, int* minimumBaseline, int* naturalBaseline) {
    RowData* d = XOJ_STYLE_ROW_BOX(widget)->d;
    *minimumBaseline = -1;
    *naturalBaseline = -1;
    int moreMin = 0;
    int moreNat = 0;
    if (d->more && gtk_widget_get_visible(d->more)) {
        gtk_widget_measure(d->more, orientation, -1, &moreMin, &moreNat, nullptr, nullptr);
    }
    if (orientation == GTK_ORIENTATION_HORIZONTAL) {
        // Narrower than everything: only the "more" button is required
        *minimum = moreMin;
        *natural = d->animActive ? std::max(moreMin, static_cast<int>(std::lround(currentAnimatedWidth(d)))) :
                                   contentNaturalWidth(d);
        return;
    }
    int min = moreMin;
    int nat = moreNat;
    for (const Slot& s: d->slots) {
        if (gtk_widget_get_visible(s.group)) {
            int m = 0;
            int n = 0;
            gtk_widget_measure(s.group, orientation, -1, &m, &n, nullptr, nullptr);
            min = std::max(min, m);
            nat = std::max(nat, n);
        }
    }
    *minimum = min;
    *natural = nat;
}

static void xoj_style_row_box_size_allocate(GtkWidget* widget, int width, int height, int /*baseline*/) {
    RowData* d = XOJ_STYLE_ROW_BOX(widget)->d;

    std::vector<size_t> visible;
    std::vector<int> widths;
    for (size_t i = 0; i < d->slots.size(); ++i) {
        if (gtk_widget_get_visible(d->slots[i].group)) {
            visible.push_back(i);
            widths.push_back(naturalWidth(d->slots[i].group));
        }
    }
    // Every separator has the same width (CSS margins included)
    int sepWidth = 0;
    if (d->moreSeparator) {
        sepWidth = naturalWidth(d->moreSeparator);
    } else if (d->slots.size() > 1) {
        sepWidth = naturalWidth(d->slots[1].separator);
    }
    const bool hasMore = d->more && gtk_widget_get_visible(d->more);
    const int moreWidth = hasMore ? naturalWidth(d->more) : 0;
    const bool animating = d->animActive;
    const int animW = animating ? static_cast<int>(std::lround(currentAnimatedWidth(d))) : width;
    const int liveTarget = animating ? contentNaturalWidth(d) : width;
    const int layoutWidth = (animating && width >= animW - 2) ? std::max(width, liveTarget) : width;
    const size_t shown =
            hasMore ? xoj::stylebar::fittingGroupCount(widths, sepWidth, moreWidth, layoutWidth) : visible.size();

    const bool rtl = gtk_widget_get_direction(widget) == GTK_TEXT_DIR_RTL;
    int usedWidth = 0;
    for (size_t k = 0; k < shown; ++k) {
        if (k > 0) {
            usedWidth += sepWidth;
        }
        usedWidth += widths[k];
    }
    if (d->more && shown < visible.size()) {
        if (shown > 0) {
            usedWidth += sepWidth;
        }
        usedWidth += moreWidth;
    }
    int x = (animating && layoutWidth > width) ? (width - usedWidth) / 2 : std::max(0, (width - usedWidth) / 2);
    auto place = [&](GtkWidget* child, int w) {
        gtk_widget_set_child_visible(child, true);
        GtkAllocation a{rtl ? width - x - w : x, 0, w, height};
        gtk_widget_size_allocate(child, &a, -1);
        x += w;
    };

    std::vector<GtkWidget*> overflow;
    size_t k = 0;  // index into `visible`
    for (size_t i = 0; i < d->slots.size(); ++i) {
        const Slot& s = d->slots[i];
        const bool isVisible = k < visible.size() && visible[k] == i;
        const bool inRow = isVisible && k < shown;
        if (s.separator) {
            if (inRow && k > 0) {
                place(s.separator, sepWidth);
            } else {
                gtk_widget_set_child_visible(s.separator, false);
            }
        }
        if (inRow) {
            place(s.group, widths[k]);
        } else {
            gtk_widget_set_child_visible(s.group, false);
            if (isVisible) {
                overflow.push_back(s.group);
            }
        }
        if (isVisible) {
            ++k;
        }
    }
    if (d->more) {
        if (shown < visible.size()) {
            if (shown > 0) {
                place(d->moreSeparator, sepWidth);
            } else {
                gtk_widget_set_child_visible(d->moreSeparator, false);
            }
            place(d->more, moreWidth);
        } else {
            gtk_widget_set_child_visible(d->moreSeparator, false);
            gtk_widget_set_child_visible(d->more, false);
        }
    }

    if (overflow != d->overflow) {
        d->overflow = std::move(overflow);
        if (d->overflowChanged) {
            d->overflowChanged();
        }
    }
}

static void xoj_style_row_box_dispose(GObject* object) {
    RowData* d = XOJ_STYLE_ROW_BOX(object)->d;
    clearWidthAnimation(d);
    if (d) {
        d->animActive = false;
        d->animFromWidth = 0.0;
        d->animProgress = 0.0;
    }
    GtkWidget* child = nullptr;
    while ((child = gtk_widget_get_first_child(GTK_WIDGET(object)))) {
        gtk_widget_unparent(child);
    }
    if (d) {
        d->slots.clear();
        d->overflow.clear();
        d->more = nullptr;
        d->moreSeparator = nullptr;
        d->overflowChanged = nullptr;
    }
    G_OBJECT_CLASS(xoj_style_row_box_parent_class)->dispose(object);
}

static void xoj_style_row_box_finalize(GObject* object) {
    delete XOJ_STYLE_ROW_BOX(object)->d;
    XOJ_STYLE_ROW_BOX(object)->d = nullptr;
    G_OBJECT_CLASS(xoj_style_row_box_parent_class)->finalize(object);
}

static void xoj_style_row_box_class_init(XojStyleRowBoxClass* klass) {
    GObjectClass* objectClass = G_OBJECT_CLASS(klass);
    objectClass->dispose = xoj_style_row_box_dispose;
    objectClass->finalize = xoj_style_row_box_finalize;
    GtkWidgetClass* widgetClass = GTK_WIDGET_CLASS(klass);
    widgetClass->measure = xoj_style_row_box_measure;
    widgetClass->size_allocate = xoj_style_row_box_size_allocate;
    // Styled like a box (the header bar's .toolbar rules apply to it)
    gtk_widget_class_set_css_name(widgetClass, "box");
}

static void xoj_style_row_box_init(XojStyleRowBox* self) {
    self->d = new RowData();
    gtk_widget_set_overflow(GTK_WIDGET(self), GTK_OVERFLOW_HIDDEN);
}

GtkWidget* xoj_style_row_box_new() { return GTK_WIDGET(g_object_new(XOJ_TYPE_STYLE_ROW_BOX, nullptr)); }

void xoj_style_row_box_append_group(XojStyleRowBox* self, GtkWidget* group) {
    g_return_if_fail(XOJ_IS_STYLE_ROW_BOX(self));
    RowData* d = self->d;
    GtkWidget* separator = d->slots.empty() ? nullptr : newSeparator();
    // Children stay in visual order (the "more" button last): keyboard focus and CSS follow it
    GtkWidget* before = d->moreSeparator;
    if (separator) {
        gtk_widget_insert_before(separator, GTK_WIDGET(self), before);
    }
    gtk_widget_insert_before(group, GTK_WIDGET(self), before);
    d->slots.push_back({separator, group});
    gtk_widget_queue_resize(GTK_WIDGET(self));
}

void xoj_style_row_box_remove_group(XojStyleRowBox* self, GtkWidget* group) {
    g_return_if_fail(XOJ_IS_STYLE_ROW_BOX(self));
    RowData* d = self->d;
    const auto slot =
            std::find_if(d->slots.begin(), d->slots.end(), [group](const Slot& s) { return s.group == group; });
    g_return_if_fail(slot != d->slots.end());
    GtkWidget* separator = slot->separator;
    // Before the widgets go: that may lead back here
    d->slots.erase(slot);
    if (const auto it = std::find(d->overflow.begin(), d->overflow.end(), group); it != d->overflow.end()) {
        d->overflow.erase(it);
    }
    if (separator) {
        gtk_widget_unparent(separator);
    }
    gtk_widget_unparent(group);
    gtk_widget_queue_resize(GTK_WIDGET(self));
}

void xoj_style_row_box_set_more(XojStyleRowBox* self, GtkWidget* more) {
    g_return_if_fail(XOJ_IS_STYLE_ROW_BOX(self));
    g_return_if_fail(self->d->more == nullptr);
    RowData* d = self->d;
    d->moreSeparator = newSeparator();
    d->more = more;
    gtk_widget_set_parent(d->moreSeparator, GTK_WIDGET(self));
    gtk_widget_set_parent(more, GTK_WIDGET(self));
    gtk_widget_queue_resize(GTK_WIDGET(self));
}

void xoj_style_row_box_set_overflow_callback(XojStyleRowBox* self, std::function<void()> callback) {
    g_return_if_fail(XOJ_IS_STYLE_ROW_BOX(self));
    self->d->overflowChanged = std::move(callback);
}

const std::vector<GtkWidget*>& xoj_style_row_box_get_overflow(XojStyleRowBox* self) {
    static const std::vector<GtkWidget*> none;
    g_return_val_if_fail(XOJ_IS_STYLE_ROW_BOX(self), none);
    return self->d->overflow;
}

int xoj_style_row_box_content_natural_width(XojStyleRowBox* self) {
    g_return_val_if_fail(XOJ_IS_STYLE_ROW_BOX(self), 0);
    return contentNaturalWidth(self->d);
}

void xoj_style_row_box_stop_width_animation(XojStyleRowBox* self) {
    g_return_if_fail(XOJ_IS_STYLE_ROW_BOX(self));
    RowData* d = self->d;
    if (!d) {
        return;
    }
    const bool wasActive = d->widthAnim != nullptr || d->animActive;
    clearWidthAnimation(d);
    d->animActive = false;
    d->animFromWidth = 0.0;
    d->animProgress = 0.0;
    if (wasActive) {
        gtk_widget_queue_resize(GTK_WIDGET(self));
    }
}

bool xoj_style_row_box_is_animating_width(XojStyleRowBox* self) {
    g_return_val_if_fail(XOJ_IS_STYLE_ROW_BOX(self), false);
    return self->d && (self->d->animActive || self->d->widthAnim != nullptr);
}

void xoj_style_row_box_animate_width(XojStyleRowBox* self, int fromWidth, int toWidth) {
    g_return_if_fail(XOJ_IS_STYLE_ROW_BOX(self));
    RowData* d = self->d;
    if (!d) {
        return;
    }
    clearWidthAnimation(d);
    GtkWidget* widget = GTK_WIDGET(self);
    if (fromWidth <= 0 || toWidth <= 0 || std::abs(toWidth - fromWidth) <= 1 || !gtk_widget_get_mapped(widget) ||
        !adw_get_enable_animations(widget)) {
        d->animActive = false;
        d->animFromWidth = 0.0;
        d->animProgress = 0.0;
        gtk_widget_queue_resize(widget);
        return;
    }
    d->animActive = true;
    d->animFromWidth = static_cast<double>(fromWidth);
    d->animProgress = 0.0;
    AdwAnimationTarget* target = adw_callback_animation_target_new(
            +[](double value, gpointer data) {
                auto* box = XOJ_STYLE_ROW_BOX(data);
                if (!box->d) {
                    return;
                }
                box->d->animProgress = value;
                gtk_widget_queue_resize(GTK_WIDGET(box));
            },
            self, nullptr);
    d->widthAnim = adw_timed_animation_new(widget, 0.0, 1.0, 180, target);
    adw_timed_animation_set_easing(ADW_TIMED_ANIMATION(d->widthAnim), ADW_EASE_OUT_CUBIC);
    d->animDoneId = g_signal_connect(d->widthAnim, "done", G_CALLBACK(+[](AdwAnimation*, gpointer data) {
                                         auto* box = XOJ_STYLE_ROW_BOX(data);
                                         if (!box->d) {
                                             return;
                                         }
                                         box->d->animDoneId = 0;
                                         box->d->animActive = false;
                                         box->d->animFromWidth = 0.0;
                                         box->d->animProgress = 0.0;
                                         g_clear_object(&box->d->widthAnim);
                                         gtk_widget_queue_resize(GTK_WIDGET(box));
                                     }),
                                     self);
    gtk_widget_queue_resize(widget);
    adw_animation_play(d->widthAnim);
}
