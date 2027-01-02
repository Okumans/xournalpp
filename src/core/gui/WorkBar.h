/*
 * Xournal++
 *
 * The bar at the bottom of the window which shows work that is going on
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>     // for array
#include <cstddef>   // for size_t
#include <optional>  // for optional
#include <string>    // for string

#include <gtk/gtk.h>  // for GtkLabel, GtkProgressBar, GtkWidget

class MainWindow;

/**
 * An export and a job which blocks the application can go on at the same time: the user may save during an export. The
 * bar shows the one which comes first in Work, and the other one when that has ended.
 */
class WorkBar final {
public:
    enum class Work : size_t {
        EXPORT,  ///< Takes longest, and the Cancel button in the bar belongs to it
        JOB,     ///< See Control::block()
    };

    explicit WorkBar(MainWindow& window);
    WorkBar(const WorkBar&) = delete;
    WorkBar& operator=(const WorkBar&) = delete;

    void begin(Work work, std::string text, std::string tooltip = {});
    // These do nothing if the work has not begun or has ended
    void setText(Work work, std::string text, std::string tooltip = {});
    /// @param fraction in [0, 1]. Empty: it goes on, but nobody knows how far it is
    void setFraction(Work work, std::optional<double> fraction);
    void end(Work work);

private:
    struct State {
        std::string text;
        std::string tooltip;
        std::optional<double> fraction = 0.0;  ///< See setFraction()
    };

    std::optional<State>& stateOf(Work work) { return states[static_cast<size_t>(work)]; }
    /// nullptr if nothing goes on
    const State* shown() const;
    void update();

    std::array<std::optional<State>, 2> states;
    GtkWidget* bar;
    GtkLabel* label;
    GtkProgressBar* progress;
};
