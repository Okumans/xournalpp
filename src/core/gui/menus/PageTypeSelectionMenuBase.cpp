#include "PageTypeSelectionMenuBase.h"


#include <glib-object.h>  // for G_CALLBACK, g_sig...

#include "control/pagetype/PageTypeHandler.h"       // for PageTypeInfo, Pag...
#include "control/settings/PageTemplateSettings.h"  // for PageTemplateSettings
#include "control/settings/Settings.h"              // for Settings
#include "util/raii/GVariantSPtr.h"

GVariant* PageTypeSelectionMenuBase::targetOf(const std::optional<PageType>& pt) {
    // No page type has an empty style
    return g_variant_new("(ss)", pt ? pt->id.c_str() : "", pt ? pt->config.c_str() : "");
}

std::optional<PageType> PageTypeSelectionMenuBase::pageTypeOf(GVariant* target) {
    const char* id = nullptr;
    const char* config = nullptr;
    g_variant_get(target, "(&s&s)", &id, &config);
    if (*id == '\0') {
        return std::nullopt;
    }
    return PageType(id, config);
}


PageTypeSelectionMenuBase::PageTypeSelectionMenuBase(PageTypeHandler* typesHandler, const Settings* settings,
                                                     const std::string_view& actionName):
        selectedPT(settings->getPageTemplateSettings().getPageInsertType()),
        typeSelectionAction(
                g_simple_action_new_stateful(actionName.data(), G_VARIANT_TYPE("(ss)"), targetOf(selectedPT)),
                xoj::util::adopt),
        types(typesHandler) {
    g_signal_connect(G_OBJECT(typeSelectionAction.get()), "change-state", G_CALLBACK(changeSelectionCallback), this);

    // The GAction is not yet added to any GActionMap/GActionGroup - do it in derived classes
}

void PageTypeSelectionMenuBase::changeSelectionCallback(GSimpleAction*, GVariant* parameter,
                                                        PageTypeSelectionMenuBase* self) {
    const auto pt = pageTypeOf(parameter);
    const PageTypeInfo* info = pt ? self->types->getInfoOn(*pt) : nullptr;
    if (pt && !info) {
        return;  // There is no entry for it (anymore)
    }

    self->entryChosen(parameter, info);
}

void PageTypeChoiceMenu::entryChosen(GVariant* target, const PageTypeInfo* info) {
    GSimpleAction* action = typeSelectionAction.get();
    if (g_variant_equal(target,
                        xoj::util::GVariantSPtr(g_action_get_state(G_ACTION(action)), xoj::util::adopt).get())) {
        return;
    }

    g_simple_action_set_state(action, target);
    selectedPT = info ? std::make_optional(info->page) : std::nullopt;
    entrySelected(info);
}

void PageTypeSelectionMenuBase::setSelectedPT(const std::optional<PageType>& selected) {
    if (this->selectedPT != selected) {
        g_simple_action_set_state(typeSelectionAction.get(), targetOf(selected));
        this->selectedPT = selected;
    }
}
