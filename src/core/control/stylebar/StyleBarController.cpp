#include "StyleBarController.h"

#include <utility>  // for move

#include "control/stylebar/SelectionStyleProvider.h"   // for SelectionStyleProvider
#include "control/stylebar/TextEditorStyleProvider.h"  // for TextEditorStyleProvider
#include "control/stylebar/ToolStyleProvider.h"        // for ToolStyleProvider

namespace xoj::stylebar {

namespace {
/// Sets a flag for a scope and restores its previous value, whatever leaves the scope
class FlagScope {
public:
    explicit FlagScope(bool& flag): flag(flag), previous(flag) { flag = true; }
    ~FlagScope() { flag = previous; }
    FlagScope(const FlagScope&) = delete;
    FlagScope& operator=(const FlagScope&) = delete;

private:
    bool& flag;
    bool previous;
};
}  // namespace

StyleBarController::StyleBarController() = default;

void StyleBarController::addProviders(const StyleContext& context) {
    providers.push_back(std::make_unique<TextEditorStyleProvider>(context));
    providers.push_back(std::make_unique<SelectionStyleProvider>(context));
    providers.push_back(std::make_unique<ToolStyleProvider>(context));
}

StyleBarController::StyleBarController(std::vector<std::unique_ptr<StyleBarProvider>> providers):
        providers(std::move(providers)) {}

StyleBarController::~StyleBarController() = default;

StyleBarProvider* StyleBarController::activeProvider() const {
    for (auto& provider: providers) {
        if (provider->isActive()) {
            return provider.get();
        }
    }
    return nullptr;
}

StyleBarState StyleBarController::state() const {
    if (const StyleBarProvider* provider = activeProvider()) {
        return provider->state();
    }
    return StyleBarState{};
}

void StyleBarController::apply(const StyleEdit& edit) {
    StyleBarProvider* provider = activeProvider();
    if (!provider) {
        return;
    }
    // Adding undo actions, rebuilding the selection and changing tool settings all notify: send one notification at
    // the end
    const Hold hold(*this);
    provider->apply(edit);
}

StyleBarController::Hold::Hold(StyleBarController& controller): controller(controller) { ++controller.holds; }

StyleBarController::Hold::~Hold() {
    if (--controller.holds == 0) {
        controller.notifyChanged();
    }
}

void StyleBarController::setStateListener(std::function<void()> cb) { listener = std::move(cb); }

void StyleBarController::notifyChanged() {
    if (holds > 0 || !listener) {
        return;
    }
    if (inListener) {
        pendingNotification = true;
        return;
    }
    {
        FlagScope running(inListener);
        pendingNotification = false;
        listener();
    }
    if (pendingNotification) {
        // The listener changed something the state depends on: tell it once more, without looping
        FlagScope running(inListener);
        pendingNotification = false;
        listener();
        pendingNotification = false;
    }
}

}  // namespace xoj::stylebar
