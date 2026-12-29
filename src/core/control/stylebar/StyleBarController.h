/*
 * Xournal++
 *
 * Connects the style bar to the context it is about: the text editor, else the selection, else the selected tool
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <memory>      // for unique_ptr
#include <vector>      // for vector

#include "control/stylebar/StyleBarModel.h"     // for StyleBarState, StyleEdit
#include "control/stylebar/StyleBarProvider.h"  // for StyleBarProvider
#include "control/stylebar/StyleBarSource.h"    // for StyleBarSource

namespace xoj::stylebar {

struct StyleContext;

class StyleBarController: public StyleBarSource {
public:
    /// Hidden, until there are providers
    StyleBarController();
    /// With the given providers, by priority
    explicit StyleBarController(std::vector<std::unique_ptr<StyleBarProvider>> providers);
    ~StyleBarController() override;

    /// Those of the application, by priority: TextEditorStyleProvider, SelectionStyleProvider, ToolStyleProvider
    void addProviders(const StyleContext& context);

    /// The state of the first active provider; Hidden if none is
    StyleBarState state() const override;

    /// Routes the edit to the first active provider; Hidden does nothing. The notifications raised on the way are
    /// held back and sent once at the end.
    void apply(const StyleEdit& edit) override;

    /// The bar subscribes here. A new listener replaces the old one; an empty function unsubscribes.
    void setStateListener(std::function<void()> cb) override;

    /// To be called whenever something the state depends on changed (tool, tool settings, selection, text editor,
    /// undo history). A notification raised while the listener runs is remembered and delivered once more when it
    /// returns (what it raises during that second delivery is dropped). While apply() runs, the notifications are
    /// held back and sent once at the end.
    void notifyChanged();

    /// While it lives, the notifications are held back; one is sent when the outermost ends. For a command which ends
    /// the selection and makes it anew: the bar does not see the moment without one
    class [[nodiscard]] Hold {
    public:
        explicit Hold(StyleBarController& controller);
        ~Hold();
        Hold(const Hold&) = delete;
        Hold& operator=(const Hold&) = delete;

    private:
        StyleBarController& controller;
    };
    Hold holdNotifications() { return Hold(*this); }

private:
    StyleBarProvider* activeProvider() const;

    std::vector<std::unique_ptr<StyleBarProvider>> providers;
    std::function<void()> listener;
    bool inListener = false;
    int holds = 0;
    /// A notification came in while the listener was running
    bool pendingNotification = false;
};

}  // namespace xoj::stylebar
