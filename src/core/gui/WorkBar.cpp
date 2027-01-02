#include "WorkBar.h"

#include <algorithm>  // for clamp, find_if
#include <utility>    // for move

#include "MainWindow.h"  // for MainWindow

WorkBar::WorkBar(MainWindow& window):
        bar(window.get("statusbar")),
        label(GTK_LABEL(window.get("lbState"))),
        progress(GTK_PROGRESS_BAR(window.get("pgState"))) {}

void WorkBar::begin(Work work, std::string text, std::string tooltip) {
    stateOf(work) = State{std::move(text), std::move(tooltip)};
    update();
}

void WorkBar::setText(Work work, std::string text, std::string tooltip) {
    if (auto& state = stateOf(work)) {
        state->text = std::move(text);
        state->tooltip = std::move(tooltip);
        update();
    }
}

void WorkBar::setFraction(Work work, std::optional<double> fraction) {
    auto& state = stateOf(work);
    if (!state) {
        return;
    }
    state->fraction = fraction;
    if (!fraction && shown() == &*state) {
        gtk_progress_bar_pulse(progress);
    }
    update();
}

void WorkBar::end(Work work) {
    stateOf(work).reset();
    update();
}

auto WorkBar::shown() const -> const State* {
    const auto it = std::ranges::find_if(states, [](const auto& state) { return state.has_value(); });
    return it == states.end() ? nullptr : &**it;
}

void WorkBar::update() {
    const State* state = shown();
    if (state) {
        gtk_label_set_text(label, state->text.c_str());
        if (state->fraction) {  // Setting one ends the pulsing
            gtk_progress_bar_set_fraction(progress, std::clamp(*state->fraction, 0.0, 1.0));
        }
    }
    gtk_widget_set_tooltip_text(GTK_WIDGET(label), state && !state->tooltip.empty() ? state->tooltip.c_str() : nullptr);
    gtk_widget_set_visible(bar, state != nullptr);
}
