/*
 * Xournal++
 *
 * Forms: the control of a field in a bar, where each change holds at once
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <optional>    // for optional
#include <string>      // for string

#include <gtk/gtk.h>  // for GtkWidget, GtkPopover

#include "util/Color.h"  // for Color
#include "util/Json.h"   // for Value

namespace xoj::form {

class Field;
struct PickedFile;

/// What a control needs of its bar. All of it ends with the control
class BarHost {
public:
    virtual ~BarHost() = default;

    /// Keeps what the user chose, and shows it. @return why not, or an empty text
    virtual std::string store(const json::Value& value, const PickedFile* picked) = 0;
    /// Says why something was not kept, where the control has no room for it. The control shows the old value again
    virtual void tell(const std::string& refusal) = 0;
    /// Both. The control may be gone afterwards, unless it is called from a handler of on()
    virtual void choose(const json::Value& value, const PickedFile* picked = nullptr) = 0;

    /// Runs `fn` at the signal, which returns nothing, unless the bar is showing values
    virtual void on(gpointer object, const char* signal, std::function<void()> fn) = 0;

    struct Menu {
        GtkWidget* button;
        GtkPopover* popover;
    };
    virtual Menu newMenu(GtkWidget* content) = 0;
    /// A button with the color, which offers those of the user
    virtual GtkWidget* newColorButton(const char* tooltip, std::function<Color()> current,
                                      std::function<void(Color)> picked) = 0;
    /// What the user calls the color, or its number if there is no name for it
    virtual std::string nameOf(Color color) const = 0;
    struct Slider {
        GtkWidget* widget;
        std::function<void(double)> show;
    };
    /// @param live for each value on the way, `commit` for the one where the user stops
    virtual Slider newSlider(double min, double max, double step, std::function<void(double)> live,
                             std::function<void(double)> commit) = 0;
};

/// Shows the value which holds, never one which was refused
class BarControl {
public:
    virtual ~BarControl();
    BarControl(const BarControl&) = delete;
    BarControl& operator=(const BarControl&) = delete;

    GtkWidget* getWidget() const { return widget; }
    /// Whether the name of the field has to stand before it
    virtual bool needsName() const { return true; }
    virtual void show(const json::Value& value) = 0;

protected:
    explicit BarControl(BarHost& host): host(host) {}

    BarHost& host;
    GtkWidget* widget = nullptr;  ///< Belongs to the bar
};

/**
 * A line in a popover in which a value is typed. Enter keeps it and closes the popover, or shows below the line why
 * not. Closing the popover in another way keeps it too, only Escape gives it up.
 */
class BarEntry final {
public:
    /// The value of a text, or why there is none
    struct Reading {
        std::optional<json::Value> value;
        std::string problem;
    };
    BarEntry(BarHost& host, const Field& field, std::function<Reading(const std::string&)> read);

    GtkWidget* getWidget() const { return box; }
    /// Once
    void closeWith(GtkPopover* popover);
    /// Shows the text which holds, unless something is typed
    void show(std::string text);
    /// Gives up what is typed
    void reset();

private:
    std::string commit();
    void showMessage(const std::string& text);

    BarHost& host;
    std::function<Reading(const std::string&)> read;
    GtkWidget* box;
    GtkWidget* entry;
    GtkWidget* message;
    GtkPopover* popover = nullptr;
    std::string held;
    bool typed = false;
    bool resetting = false;
};

/// Name and description: for a tooltip
std::string tooltipOf(const Field& field);
/// The content of a popover, with the description on top
GtkWidget* newMenuContent(const Field& field);
/// A text of the user or of the plugin, cut to what fits in a bar
GtkWidget* newCutLabel();
/// Names the button for screen readers: "Width, 48"
void nameWithValue(GtkWidget* button, const Field& field, const std::string& value);

}  // namespace xoj::form
