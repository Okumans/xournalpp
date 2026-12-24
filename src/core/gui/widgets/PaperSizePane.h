/*
 * Xournal++
 *
 * The rows of a dialog to choose the size of the paper
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <string>      // for string

#include <adwaita.h>  // for AdwComboRow, AdwSpinRow, AdwPreferencesGroup
#include <gtk/gtk.h>  // for GtkToggleButton, GtkWidget

#include "gui/Builder.h"           // for Builder
#include "gui/PaperFormatUtils.h"  // for PaperFormatMenuOptionVector
#include "gui/PaperSizeModel.h"    // for PaperSizeModel

class GladeSearchpath;
class Settings;

namespace xoj::popup {

/**
 * Paper size, orientation, width, height, aspect ratio and unit, in two groups for the dialog to place. The dialog may
 * change the model, too, and then calls refresh().
 */
class PaperSizePane {
public:
    /// @param changed Called when the user has changed something, and by refresh()
    PaperSizePane(GladeSearchpath* gladeSearchPath, Settings* settings, xoj::PageSize original,
                  std::function<void()> changed);
    PaperSizePane(const PaperSizePane&) = delete;
    PaperSizePane& operator=(const PaperSizePane&) = delete;

    /// Paper size and orientation
    AdwPreferencesGroup* getPaperGroup() const { return paperGroup; }
    /// The numbers
    AdwPreferencesGroup* getSizeGroup() const { return sizeGroup; }
    GtkWidget* getInitialFocus() const { return GTK_WIDGET(paperRow); }

    /// A line below the title of the orientation
    void explainOrientation(const char* text);

    PaperSizeModel& getModel() { return model; }
    const PaperSizeModel& getModel() const { return model; }
    void refresh();

    /// Takes over what has been typed but not confirmed, and remembers the unit for the next time
    void commit();
    /// Lets Enter in a number field press the button
    static void activateOnEnter(AdwSpinRow* row, GtkWidget* button);
    void activateOnEnter(GtkWidget* button);

    /// "A4 · 21 × 29.7 cm"
    std::string describe(xoj::PageSize size) const;

private:
    double unit() const;
    /// The index in paperSizes, or its size
    size_t findPaper(xoj::PageSize size) const;
    void userTyped(AdwSpinRow* row, double shown, void (PaperSizeModel::*setter)(double));

    Settings* settings;
    std::function<void()> changed;
    PaperSizeModel model;
    int unitIndex;
    PaperFormatUtils::PaperFormatMenuOptionVector paperSizes;
    bool refreshing = false;

    Builder builder;
    AdwPreferencesGroup* paperGroup;
    AdwPreferencesGroup* sizeGroup;
    AdwComboRow* paperRow;
    GtkToggleButton* portraitButton;
    GtkToggleButton* landscapeButton;
    AdwSpinRow* widthRow;
    AdwSpinRow* heightRow;
    AdwComboRow* ratioRow;
    GtkToggleButton* lockButton;
    AdwComboRow* unitRow;
};

}  // namespace xoj::popup
