/*
 * Xournal++
 *
 * Link popover gui (displayed above a selected or highlighted link)
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>
#include <string>

#include <gtk/gtk.h>  // for GtkIMContext, GtkTextIter, GtkWidget

#include "model/Ids.h"              // for ElementId
#include "model/Link.h"             // for Link
#include "model/LinkTarget.h"       // for LinkTargetPtr
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr

class XournalView;
class XojPageView;

class LinkPopover {
public:
    LinkPopover(XournalView* view, bool markup);
    ~LinkPopover();
    void hide();
    void show();
    void popup();
    void popdown();
    bool hasLink() const;
    std::optional<xoj::util::Rectangle<double>> getRect();

    void linkTo(const Link* link);
    /// Whether it is about this link, and up to date
    bool isAbout(const Link& link) const;

private:
    void positionPopover();
    void updateLabel();

private:
    XournalView* view;
    bool markup;

    xoj::util::GObjectSPtr<GtkPopover> popover;
    GtkLabel* label = nullptr;
    // Of the link as it was at linkTo(): it may be changed, deleted or freed while the popover knows it
    ElementId link = ElementId::NONE;
    LinkTargetPtr target;
    std::optional<xoj::util::Rectangle<double>> rect = std::nullopt;

    static constexpr int POPOVER_PADDING = 2;
};
