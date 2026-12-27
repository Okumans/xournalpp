#include "LinkPopover.h"

#include <shared_mutex>  // for shared_lock
#include <string>        // for string

#include <gdk/gdk.h>  // for GdkRectangle, Gdk...

#include "control/LinkFollower.h"       // for LinkFollower
#include "gui/PageView.h"               // for PageView
#include "gui/XournalView.h"            // for XournalView
#include "gui/scroll/ScrollHandling.h"  // for getPosition
#include "model/Document.h"             // for Document
#include "util/StringUtils.h"           // for markup_escape
#include "util/i18n.h"                  // for _, FS
#include "util/safe_casts.h"            // for round_cast

LinkPopover::LinkPopover(XournalView* view, bool markup):
        view(view), markup(markup), popover(GTK_POPOVER(gtk_popover_new()), xoj::util::adopt) {
    gtk_widget_set_parent(GTK_WIDGET(this->popover.get()), view->getWidget());
    gtk_popover_set_autohide(this->popover.get(), false);
    GtkWidget* vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    this->label = GTK_LABEL(gtk_label_new(""));

    gtk_box_append(GTK_BOX(vbox), GTK_WIDGET(this->label));
    gtk_box_set_spacing(GTK_BOX(vbox), POPOVER_PADDING);
    gtk_widget_set_hexpand(GTK_WIDGET(this->label), true);
    gtk_widget_set_vexpand(GTK_WIDGET(this->label), true);
    gtk_popover_set_child(this->popover.get(), vbox);
    // The text of the label only describes the target, and the default handler does not work on Windows
    g_signal_connect(this->label, "activate-link", G_CALLBACK(+[](GtkLabel*, gchar*, gpointer data) -> gboolean {
                         auto* self = static_cast<LinkPopover*>(data);
                         if (const auto target = self->target) {
                             LinkFollower follower(self->view->getControl());
                             target->follow(follower);
                         }
                         return true;
                     }),
                     this);
}

LinkPopover::~LinkPopover() {
    if (this->popover && gtk_widget_get_parent(GTK_WIDGET(this->popover.get())) != nullptr) {
        gtk_widget_unparent(GTK_WIDGET(this->popover.get()));
    }
}

void LinkPopover::show() { gtk_widget_set_visible(GTK_WIDGET(this->popover.get()), true); }

void LinkPopover::hide() { gtk_widget_set_visible(GTK_WIDGET(this->popover.get()), false); }

void LinkPopover::popup() { gtk_popover_popup(this->popover.get()); }

void LinkPopover::popdown() { gtk_popover_popdown(this->popover.get()); }

bool LinkPopover::hasLink() const { return this->link != ElementId::NONE; }

std::optional<xoj::util::Rectangle<double>> LinkPopover::getRect() { return rect; }

void LinkPopover::updateLabel() {
    if (!hasLink()) {
        return;
    }
    std::string destination;
    if (this->target) {
        std::shared_lock lock(*this->view->getDocument());
        destination = this->target->describe(*this->view->getDocument());
    }
    if (this->markup) {
        std::string url = StringUtils::markup_escape(destination);
        std::string explanation = StringUtils::markup_escape(FS(_F("Double click to edit. CTRL + click to open.")));
        std::string str = "<a href=\"" + url + "\"> " + url + "</a> \n" + "<span size=\"smaller\"><i> " + explanation +
                          " </i></span>";
        gtk_label_set_markup(this->label, str.c_str());
    } else {
        gtk_label_set_text(this->label, destination.c_str());
    }
}

void LinkPopover::positionPopover() {
    if (!this->rect.has_value()) {
        return;
    }

    XojPageView* pageView = view->getViewFor(view->getCurrentPage());
    if (!pageView) {
        return;
    }
    auto pos = pageView->getPixelPosition();
    auto q = pageView->getXournal()->getScrollHandling()->getPosition();
    auto zoom = pageView->getZoom();
    auto r = this->rect.value();
    GdkRectangle rect{round_cast<int>(pos.x - q.x + r.x * zoom), round_cast<int>(pos.y - q.y + r.y * zoom),
                      round_cast<int>(r.width * zoom), round_cast<int>(r.height * zoom)};
    gtk_popover_set_pointing_to(this->popover.get(), &rect);
}

void LinkPopover::linkTo(const Link* link) {
    this->link = link ? link->getElementId() : ElementId::NONE;
    this->target = link ? link->getLink() : nullptr;
    this->rect = link ? std::optional(link->getBoundingBox()) : std::nullopt;
    updateLabel();
    positionPopover();
}

bool LinkPopover::isAbout(const Link& link) const {
    return this->link == link.getElementId() && sameTarget(this->target, link.getLink()) &&
           this->rect == link.getBoundingBox();
}
