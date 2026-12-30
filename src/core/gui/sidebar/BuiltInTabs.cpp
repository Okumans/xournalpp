#include "BuiltInTabs.h"

#include <functional>  // for function
#include <memory>      // for make_unique
#include <optional>    // for optional
#include <utility>     // for move

#include "control/Control.h"                         // for Control
#include "gui/IconNameHelper.h"                      // for IconNameHelper
#include "gui/sidebar/indextree/SidebarIndexPage.h"  // for SidebarIndexPage
#include "previews/layer/SidebarPreviewLayers.h"     // for SidebarPreviewLayers
#include "previews/page/SidebarPreviewPages.h"       // for SidebarPreviewPages
#include "util/Assert.h"                             // for xoj_assert
#include "util/i18n.h"                               // for _

#include "SidebarTabs.h"  // for SidebarTabs, SidebarTab

namespace xoj::sidebar {

std::vector<xoj::util::Registration> addBuiltInTabs(SidebarTabs& tabs, Control& control) {
    const IconNameHelper icons(control.getSettings());
    const CommandPlace place{CommandPlace::BUILT_IN};

    std::vector<xoj::util::Registration> registrations;
    for (SidebarTab& tab:
         std::vector<SidebarTab>{{CONTENTS_TAB, _("Contents"), icons.iconName("sidebar-index"), place,
                                  [&control] { return std::make_unique<SidebarIndexPage>(&control); }},
                                 {PAGES_TAB, _("Page Preview"), icons.iconName("sidebar-page-preview"), place,
                                  [&control] { return std::make_unique<SidebarPreviewPages>(&control); }},
                                 {LAYERS_TAB, _("Layer Preview"), icons.iconName("sidebar-layer"), place,
                                  [&control] { return std::make_unique<SidebarPreviewLayers>(&control, false); }},
                                 {LAYERSTACK_TAB, _("Layerstack Preview"), icons.iconName("sidebar-layerstack"), place,
                                  [&control] { return std::make_unique<SidebarPreviewLayers>(&control, true); }}}) {
        auto registration = tabs.add(std::move(tab));
        xoj_assert(registration);
        registrations.push_back(std::move(*registration));
    }
    return registrations;
}

}  // namespace xoj::sidebar
