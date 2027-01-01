/**
 *
 *
 */
#pragma once

#include <algorithm>
#include <cmath>
#include <type_traits>

#include <control/tools/TextEditor.h>

#include "control/AudioController.h"
#include "control/Control.h"
#include "control/NavigationHistory.h"
#include "control/PageBackgroundChangeController.h"
#include "control/ScrollHandler.h"
#include "control/ShapeToolKind.h"
#include "control/ToolEnums.h"
#include "control/ToolHandler.h"  // for ToolHandler
#include "control/UndoRedoController.h"
#include "control/align/AlignController.h"  // for AlignController
#include "control/canvastool/CanvasTool.h"
#include "control/files/DocumentOpener.h"
#include "control/files/DocumentSaver.h"
#include "control/layer/LayerController.h"
#include "control/pages/PageController.h"
#include "control/settings/Settings.h"
#include "control/stylebar/StyleBarController.h"  // for StyleBarController
#include "control/toolstyle/StyleController.h"    // for StyleController
#include "control/toolstyle/StyleDialogs.h"       // for StyleDialogs
#include "control/toolstyle/ToolController.h"     // for ToolController
#include "control/zoom/ZoomControl.h"
#include "enums/Action.enum.h"
#include "gui/MainWindow.h"
#include "gui/SearchBar.h"
#include "gui/XournalView.h"
#include "gui/dialog/RenameLayerDialog.h"
#include "gui/toolbarMenubar/ToolMenuHandler.h"
#include "model/Document.h"
#include "model/Font.h"
#include "model/StrokeStyle.h"
#include "model/XojPage.h"
#include "plugin/PluginController.h"
#include "util/Assert.h"
#include "util/PopupWindowWrapper.h"
#include "util/Util.h"
#include "util/XojMsgBox.h"
#include "util/i18n.h"

#include "ActionDatabase.h"

/**
 * Template class to store Action properties. Expected members are:
 *      * a static member function
 *              static void callback(GSimpleAction*, GVariant*, Control*);
 *      * (optional) a member type state_type. If a state_type is provided, there must be a static member function
 *              static state_type initialState(Control* ctrl);
 *      * (optional) a member type parameter_type. If both are provided, parameter_type and state_type must agree.
 *      * (optional) a member static constexpr const char* accelerators[] = {"accel1", "accel2", nullptr} for
 *          accelerators that need to be set in the code rather than in the .xml files
 *      * (optional) a static member function
 *              static bool initiallyEnabled(Control*);
 *          Defaults to [](Control*){return true;}
 *      * (optional) a member static constexpr bool editsText = true, if the action edits content. While a text field
 * has the keyboard, the accelerators of such actions belong to the field (see gui/TextFieldKeys.h)
 *      * (optional) a member type app_namespace = std::true_type if the action should be added to the app. namespace
 *          Otherwise, it is added to the win. namespace
 *
 * Note that both state_type and parameter_type must be convertible to GVariant. See util/GVariantTemplate.h
 */
template <Action action>
struct ActionProperties {};

/**
 * @brief true if the Action has a parameter
 */
template <Action a, class U = void>
struct has_param: std::false_type {};
template <Action a>
struct has_param<a, std::void_t<typename ActionProperties<a>::parameter_type>>: std::true_type {};

/**
 * @brief true if the Action has a state
 */
template <Action a, class U = void>
struct has_state: std::false_type {};
template <Action a>
struct has_state<a, std::void_t<typename ActionProperties<a>::state_type>>: std::true_type {};


/*** SPECIALIZATIONS ***/

/** File Menu **/
template <>
struct ActionProperties<Action::NEW_FILE> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getDocumentOpener().newFile(); }
};

template <>
struct ActionProperties<Action::OPEN> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getDocumentOpener().askToOpenFile(); }
};

template <>
struct ActionProperties<Action::ANNOTATE_PDF> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getDocumentOpener().askToAnnotatePdf(); }
};

template <>
struct ActionProperties<Action::SAVE> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getDocumentSaver().save(); }
};

template <>
struct ActionProperties<Action::SAVE_AS> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getDocumentSaver().saveAs(); }
};

template <>
struct ActionProperties<Action::EXPORT_AS_PDF> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->exportAsPdf(); }
};

template <>
struct ActionProperties<Action::EXPORT_AS> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->exportAs(); }
};
template <>
struct ActionProperties<Action::EXPORT_SELECTED_PAGES> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->exportSelectedPages(); }
};
template <>
struct ActionProperties<Action::PRINT> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->print(); }
};
template <>
struct ActionProperties<Action::PRINT_SELECTED_PAGES> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->printSelectedPages(); }
};
template <>
struct ActionProperties<Action::QUIT> {
    using app_namespace = std::true_type;
#ifdef __APPLE__
    static constexpr const char* accelerators[] = {"<Meta>Q", nullptr};
#else
    static constexpr const char* accelerators[] = {"<Ctrl>Q", nullptr};
#endif
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->quit(); }
};


/** Edit Menu **/
template <>
struct ActionProperties<Action::UNDO> {
    static constexpr bool editsText = true;
    static constexpr bool editsDocument = true;
#ifdef __APPLE__
    static constexpr const char* accelerators[] = {"<Meta>Z", nullptr};
#else
    static constexpr const char* accelerators[] = {"<Ctrl>Z", nullptr};
#endif
    static bool initiallyEnabled(Control* ctrl) { return ctrl->undoRedo->canUndo(); }
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        if (auto* editor = ctrl->getTextEditor(); editor && editor->undoTextEdit()) {
            return;
        }
        UndoRedoController::undo(ctrl);
    }
};
template <>
struct ActionProperties<Action::REDO> {
    static constexpr bool editsText = true;
    static constexpr bool editsDocument = true;
#ifdef __APPLE__
    static constexpr const char* accelerators[] = {"<Meta><Shift>Z", "<Meta>Y", nullptr};
#else
    static constexpr const char* accelerators[] = {"<Ctrl>R", "<Ctrl><Shift>Z", "<Ctrl>Y", nullptr};
#endif
    static bool initiallyEnabled(Control* ctrl) { return ctrl->undoRedo->canRedo(); }
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        if (auto* editor = ctrl->getTextEditor(); editor && editor->redoTextEdit()) {
            return;
        }
        UndoRedoController::redo(ctrl);
    }
};
template <>
struct ActionProperties<Action::CUT> {
    static constexpr bool editsText = true;
    static constexpr bool editsDocument = true;
#ifdef __APPLE__
    static constexpr const char* accelerators[] = {"<Meta>X", "Cut", nullptr};
#else
    static constexpr const char* accelerators[] = {"<Ctrl>X", "Cut", nullptr};
#endif
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->cut(); }
};
template <>
struct ActionProperties<Action::COPY> {
    static constexpr bool editsText = true;
#ifdef __APPLE__
    static constexpr const char* accelerators[] = {"<Meta>C", "Copy", nullptr};
#else
    static constexpr const char* accelerators[] = {"<Ctrl>C", "Copy", nullptr};
#endif
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->copy(); }
};
template <>
struct ActionProperties<Action::PASTE> {
    static constexpr bool editsText = true;
    static constexpr bool editsDocument = true;
#ifdef __APPLE__
    static constexpr const char* accelerators[] = {"<Meta>V", "Paste", nullptr};
#else
    static constexpr const char* accelerators[] = {"<Ctrl>V", "Paste", nullptr};
#endif
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->paste(); }
};
template <>
struct ActionProperties<Action::SEARCH> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        ctrl->clearSelectionEndText();
        ctrl->getSearchBar()->showSearchBar(true);
    }
};

template <>
struct ActionProperties<Action::SELECT_ALL> {
    static constexpr bool editsText = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->selectAllOnPage(); }
};
template <>
struct ActionProperties<Action::DELETE> {
    static constexpr bool editsText = true;
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        if (!ctrl->getWindow()->getXournal()->actionDelete()) {
            ctrl->deleteSelection();
        }
    }
};

/** Only enabled when there is a selection (see Control::setClipboardHandlerSelection()), or while a text is edited (see
 *  TextEditor::updateFormattingActions()) */
template <>
struct ActionProperties<Action::EDIT_LINK> {
    static constexpr bool editsDocument = true;
    static bool initiallyEnabled(Control*) { return false; }
    static constexpr const char* accelerators[] = {"<Ctrl><Shift>k", nullptr};
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->editLink(); }
};

template <>
struct ActionProperties<Action::ARRANGE_SELECTION_ORDER> {
    static constexpr bool editsDocument = true;
    using parameter_type = EditSelection::OrderChange;
    static void callback(GSimpleAction*, GVariant* p, Control* ctrl) {
        auto change = getGVariantValue<EditSelection::OrderChange>(p);
        xoj_assert(change <= EditSelection::OrderChange::SendToBack);
        ctrl->reorderSelection(change);
    }
};

/** All only usable with a selection, see xoj::align::AlignController. The keys are in ui/mainmenubar.xml */
template <>
struct ActionProperties<Action::ALIGN_SELECTION> {
    static constexpr bool editsDocument = true;
    static constexpr bool editsText = true;  // Alt with a letter stays with a text field
    using parameter_type = xoj::align::AlignEdge;
    static bool initiallyEnabled(Control*) { return false; }
    static void callback(GSimpleAction*, GVariant* p, Control* ctrl) {
        ctrl->getAlignController().align(getGVariantValue<xoj::align::AlignEdge>(p));
    }
};

template <>
struct ActionProperties<Action::ALIGN_TO> {
    using state_type = xoj::align::AlignTo;
    using parameter_type = xoj::align::AlignTo;
    static state_type initialState(Control*) { return xoj::align::AlignTo::SELECTION; }
    static bool initiallyEnabled(Control*) { return false; }
    static void callback(GSimpleAction*, GVariant* p, Control* ctrl) {
        // It sets the state: one object is aligned to the page, whatever was asked for
        ctrl->getAlignController().setTarget(getGVariantValue<xoj::align::AlignTo>(p));
    }
};

/// The entry of ALIGN_TO in the menu which can only be used while an object is chosen: an action is on or off as a
/// whole
template <>
struct ActionProperties<Action::ALIGN_TO_CHOSEN>: ActionProperties<Action::ALIGN_TO> {};

template <>
struct ActionProperties<Action::ALIGN_TO_NEXT> {
    static constexpr bool editsText = true;
    static bool initiallyEnabled(Control*) { return false; }
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getAlignController().chooseNext(); }
};

template <>
struct ActionProperties<Action::SPACE_SELECTION> {
    static constexpr bool editsDocument = true;
    static constexpr bool editsText = true;
    using parameter_type = xoj::align::SpaceAxis;
    static bool initiallyEnabled(Control*) { return false; }
    static void callback(GSimpleAction*, GVariant* p, Control* ctrl) {
        ctrl->getAlignController().spaceEvenly(getGVariantValue<xoj::align::SpaceAxis>(p));
    }
};

template <>
struct ActionProperties<Action::MOVE_SELECTION_LAYER_UP> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        // moveSelectionToLayer takes layer number (layerid - 1) not id
        // therefore the new layer is "layerid - 1 + 1"
        ctrl->moveSelectionToLayer(ctrl->getCurrentPage()->getSelectedLayerId());
    }
};

template <>
struct ActionProperties<Action::MOVE_SELECTION_LAYER_DOWN> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        if (ctrl->getLayerController()->getCurrentLayerId() >= 2) {
            // moveSelectionToLayer takes layer number (layerid - 1) not id
            // therefore the new layer is "layerid - 1 - 1"
            ctrl->moveSelectionToLayer(ctrl->getCurrentPage()->getSelectedLayerId() - 2);
        }
    }
};

template <>
struct ActionProperties<Action::ROTATION_SNAPPING> {
    using state_type = bool;
    static state_type initialState(Control* ctrl) { return ctrl->getSettings()->isSnapRotation(); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        bool enable = g_variant_get_boolean(p);
        ctrl->setRotationSnapping(enable);
    }
};

template <>
struct ActionProperties<Action::GRID_SNAPPING> {
    using state_type = bool;
    static state_type initialState(Control* ctrl) { return ctrl->getSettings()->isSnapGrid(); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        bool enable = g_variant_get_boolean(p);
        ctrl->setGridSnapping(enable);
    }
};

template <>
struct ActionProperties<Action::PREFERENCES> {
    using app_namespace = std::true_type;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->showSettings(); }
};


/** View Menu **/
template <>
struct ActionProperties<Action::PAIRED_PAGES_MODE> {
    using state_type = bool;
    static state_type initialState(Control* ctrl) { return ctrl->getSettings()->isShowPairedPages(); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        bool enabled = g_variant_get_boolean(p);
        ctrl->setViewPairedPages(enabled);
    }
};

template <>
struct ActionProperties<Action::PAIRED_PAGES_OFFSET> {
    using state_type = int;
    static state_type initialState(Control* ctrl) { return ctrl->getSettings()->getPairsOffset(); }
    static bool accepts(GVariant* v) {
        return g_variant_is_of_type(v, G_VARIANT_TYPE_INT32) && g_variant_get_int32(v) >= 0;
    }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        int offset = g_variant_get_int32(p);
        ctrl->setPairsOffset(offset);
    }
};

template <>
struct ActionProperties<Action::PRESENTATION_MODE> {
    using state_type = bool;
    static state_type initialState(Control* ctrl) { return ctrl->getSettings()->isPresentationMode(); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        bool enabled = g_variant_get_boolean(p);
        ctrl->setViewPresentationMode(enabled);
    }
};

template <>
struct ActionProperties<Action::FULLSCREEN> {
    using state_type = bool;
    static constexpr state_type initialState(Control*) { return false; }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        bool enabled = g_variant_get_boolean(p);
        ctrl->setViewFullscreenMode(enabled);
    }
};

template <>
struct ActionProperties<Action::SHOW_SIDEBAR> {
    using state_type = bool;
    static state_type initialState(Control* ctrl) { return ctrl->getSettings()->isSidebarVisible(); }
    static void callback(GSimpleAction*, GVariant* p, Control* ctrl) { ctrl->setShowSidebar(g_variant_get_boolean(p)); }
};

template <>
struct ActionProperties<Action::SHOW_TOOLBAR> {
    using state_type = bool;
    static state_type initialState(Control* ctrl) { return ctrl->getSettings()->isToolbarVisible(); }
    static void callback(GSimpleAction*, GVariant* p, Control* ctrl) { ctrl->setShowToolbar(g_variant_get_boolean(p)); }
};

template <>
struct ActionProperties<Action::SET_LAYOUT_VERTICAL> {
    using state_type = bool;
    using parameter_type = state_type;
    static state_type initialState(Control* ctrl) { return ctrl->getSettings()->getViewLayoutVert(); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        bool vertical = g_variant_get_boolean(p);
        ctrl->setViewLayoutVert(vertical);
    }
};

template <>
struct ActionProperties<Action::SET_LAYOUT_RIGHT_TO_LEFT> {
    using state_type = bool;
    using parameter_type = state_type;
    static state_type initialState(Control* ctrl) { return ctrl->getSettings()->getViewLayoutR2L(); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        bool rightToLeft = g_variant_get_boolean(p);
        ctrl->setViewLayoutR2L(rightToLeft);
    }
};

template <>
struct ActionProperties<Action::SET_LAYOUT_BOTTOM_TO_TOP> {
    using state_type = bool;
    using parameter_type = state_type;
    static state_type initialState(Control* ctrl) { return ctrl->getSettings()->getViewLayoutB2T(); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        bool bottomToTop = g_variant_get_boolean(p);
        ctrl->setViewLayoutB2T(bottomToTop);
    }
};

template <>
struct ActionProperties<Action::SET_COLUMNS_OR_ROWS> {
    using state_type = int;
    using parameter_type = state_type;
    static state_type initialState(Control* ctrl) {
        auto* settings = ctrl->getSettings();
        return settings->isViewFixedRows() ? -settings->getViewRows() : settings->getViewColumns();
    }
    static bool accepts(GVariant* v) {
        return g_variant_is_of_type(v, G_VARIANT_TYPE_INT32) && g_variant_get_int32(v) != 0 &&
               g_variant_get_int32(v) != G_MININT32;  // negative: rows
    }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        int value = g_variant_get_int32(p);
        xoj_assert(value != 0);
        if (value > 0) {
            ctrl->setViewColumns(value);
        } else {
            ctrl->setViewRows(std::abs(value));
        }
    }
};


/*
 * Zoom callbacks are postponed to later in the UI Thread
 * On slower machine this feels more fluent.
 */
template <>
struct ActionProperties<Action::ZOOM_IN> {
#ifdef __APPLE__
    static constexpr const char* accelerators[] = {"<Meta>plus", "<Meta>KP_Add", "<Meta>equal", nullptr};
#else
    static constexpr const char* accelerators[] = {"<Ctrl>plus", "<Ctrl>KP_Add", "<Ctrl>equal", nullptr};
#endif
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        auto* zoom = ctrl->getZoomControl();
        Util::execInUiThread([zoom, alive = zoom->getAliveToken()]() {
            if (alive) {
                zoom->zoomOneStep(ZOOM_IN);
            }
        });
    }
};

template <>
struct ActionProperties<Action::ZOOM_OUT> {
#ifdef __APPLE__
    static constexpr const char* accelerators[] = {"<Meta>minus", "<Meta>KP_Subtract", nullptr};
#else
    static constexpr const char* accelerators[] = {"<Ctrl>minus", "<Ctrl>KP_Subtract", nullptr};
#endif
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        auto* zoom = ctrl->getZoomControl();
        Util::execInUiThread([zoom, alive = zoom->getAliveToken()]() {
            if (alive) {
                zoom->zoomOneStep(ZOOM_OUT);
            }
        });
    }
};

template <>
struct ActionProperties<Action::ZOOM_100> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        auto* zoom = ctrl->getZoomControl();
        Util::execInUiThread([zoom, alive = zoom->getAliveToken()]() {
            if (alive) {
                zoom->zoom100();
            }
        });
    }
};

template <>
struct ActionProperties<Action::ZOOM_FIT> {
    using state_type = bool;
    static state_type initialState(Control* ctrl) { return ctrl->getZoomControl()->isZoomFitMode(); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        bool enabled = g_variant_get_boolean(p);
        auto* zoom = ctrl->getZoomControl();
        Util::execInUiThread([enabled, zoom, alive = zoom->getAliveToken()]() {
            if (!alive) {
                return;
            }
            if (enabled) {
                zoom->updateZoomFitValue();
            }
            // enable/disable ZoomFit
            zoom->setZoomFitMode(enabled);
        });
    }
};

template <>
struct ActionProperties<Action::ZOOM> {
    using state_type = double;
    static state_type initialState(Control* ctrl) { return ctrl->getZoomControl()->getZoom(); }
    static bool accepts(GVariant* v) {
        return g_variant_is_of_type(v, G_VARIANT_TYPE_DOUBLE) && std::isfinite(g_variant_get_double(v)) &&
               g_variant_get_double(v) > 0;
    }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        const double scale = std::clamp<double>(g_variant_get_double(p), DEFAULT_ZOOM_MIN, DEFAULT_ZOOM_MAX);
        g_simple_action_set_state(ga, makeGVariant(scale));
        auto* zoomctrl = ctrl->getZoomControl();
        Util::execInUiThread([scale, zoomctrl, alive = zoomctrl->getAliveToken()]() {
            if (!alive) {
                return;
            }
            double newZoom = zoomctrl->getZoom100Value() * scale;
            zoomctrl->setZoomFitMode(false);
            zoomctrl->startZoomSequence();
            zoomctrl->zoomSequenceChange(newZoom, false);
            zoomctrl->endZoomSequence();
        });
    }
};

/** Navigation menu **/
template <>
struct ActionProperties<Action::GOTO_FIRST> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getScrollHandler()->goToFirstPage(); }
};
template <>
struct ActionProperties<Action::GOTO_PREVIOUS> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getScrollHandler()->goToPreviousPage(); }
};

template <>
struct ActionProperties<Action::GOTO_PAGE> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->gotoPage(); }
};
template <>
struct ActionProperties<Action::GOTO_NEXT> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getScrollHandler()->goToNextPage(); }
};
template <>
struct ActionProperties<Action::GOTO_LAST> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getScrollHandler()->goToLastPage(); }
};

template <>
struct ActionProperties<Action::GOTO_NEXT_ANNOTATED_PAGE> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        ctrl->getScrollHandler()->scrollToAnnotatedPage(true);
    }
};

template <>
struct ActionProperties<Action::GOTO_PREVIOUS_ANNOTATED_PAGE> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        ctrl->getScrollHandler()->scrollToAnnotatedPage(false);
    }
};

template <>
struct ActionProperties<Action::NAVIGATE_BACK> {
    static bool initiallyEnabled(Control*) { return false; }
    static constexpr const char* accelerators[] = {"<Alt>Left", nullptr};
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getNavigationHistory()->navigate(-1); }
};

template <>
struct ActionProperties<Action::NAVIGATE_FORWARD> {
    static bool initiallyEnabled(Control*) { return false; }
    static constexpr const char* accelerators[] = {"<Alt>Right", nullptr};
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getNavigationHistory()->navigate(1); }
};


/** Journal Menu **/
template <>
struct ActionProperties<Action::NEW_PAGE_BEFORE> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        ctrl->getPageBackgroundChangeController()->insertNewPage(ctrl->getCurrentPageNo());
    }
};

template <>
struct ActionProperties<Action::NEW_PAGE_AFTER> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        ctrl->getPageBackgroundChangeController()->insertNewPage(ctrl->getCurrentPageNo() + 1);
    }
};

template <>
struct ActionProperties<Action::NEW_PAGE_AT_END> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        ctrl->getPageBackgroundChangeController()->insertNewPage(ctrl->getDocument()->getPageCount());
    }
};

template <>
struct ActionProperties<Action::DUPLICATE_PAGE> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        auto& pages = ctrl->getPageController();
        pages.duplicatePages(pages.selectedPages());
    }
};
template <>
struct ActionProperties<Action::MOVE_PAGE_TOWARDS_BEGINNING> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        auto& pages = ctrl->getPageController();
        pages.movePagesTowardsBeginning(pages.selectedPages());
    }
};
template <>
struct ActionProperties<Action::MOVE_PAGE_TOWARDS_END> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        auto& pages = ctrl->getPageController();
        pages.movePagesTowardsEnd(pages.selectedPages());
    }
};

template <>
struct ActionProperties<Action::APPEND_NEW_PDF_PAGES> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getPageController().appendNewPdfPages(); }
};
template <>
struct ActionProperties<Action::INSERT_PDF_PAGES> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->insertPdfPages(); }
};
template <>
struct ActionProperties<Action::ROTATE_PAGE_CW> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        auto& pages = ctrl->getPageController();
        pages.rotatePages(pages.selectedPages(), 90);
    }
};
template <>
struct ActionProperties<Action::ROTATE_PAGE_CCW> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        auto& pages = ctrl->getPageController();
        pages.rotatePages(pages.selectedPages(), 270);
    }
};
template <>
struct ActionProperties<Action::ROTATE_PAGE_180> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        auto& pages = ctrl->getPageController();
        pages.rotatePages(pages.selectedPages(), 180);
    }
};
template <>
struct ActionProperties<Action::CONFIGURE_PAGE_TEMPLATE> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->paperTemplate(); }
};
template <>
struct ActionProperties<Action::DELETE_PAGE> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        auto& pages = ctrl->getPageController();
        pages.deletePages(pages.selectedPages());
    }
};

template <>
struct ActionProperties<Action::PAPER_FORMAT> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->paperFormat(); }
};
template <>
struct ActionProperties<Action::PAPER_BACKGROUND_COLOR> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->changePageBackgroundColor(); }
};


/** Tool menu **/
template <>
struct ActionProperties<Action::SELECT_TOOL> {
    using state_type = ToolType;
    using parameter_type = state_type;
    static state_type initialState(Control* ctrl) { return ctrl->getToolHandler()->getActiveTool()->getToolType(); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        ToolType tt = getGVariantValue<ToolType>(p);
        xoj_assert(tt < TOOL_END_ENTRY);
        if (requiresClearedSelection(tt)) {
            ctrl->clearSelection();
        }
        ctrl->getToolController().selectTool(tt);
    }
};

template <>
struct ActionProperties<Action::SELECT_DEFAULT_TOOL> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getToolController().selectDefaultTool(); }
};

/*
 * To have the menu entries drawn as check boxes and not as radio buttons, each pen/highlighter drawing type has a
 * boolean-state action (on/off). This action cannot take a parameter: we need one callback per drawing type
 */
template <DrawingType type>
struct ActionPropDrawingTypes {
    using state_type = bool;
    static state_type initialState(Control* ctrl) {
        return ctrl->getToolHandler()->getActiveTool()->getDrawingType() == type;
    }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        auto* actionDB = ctrl->getActionDatabase();

        actionDB->setActionState(Action::TOOL_DRAW_SHAPE_RECOGNIZER, false);
        actionDB->setActionState(Action::TOOL_DRAW_COORDINATE_SYSTEM, false);
        actionDB->setActionState(Action::TOOL_DRAW_SPLINE, false);

        g_simple_action_set_state(ga, p);
        bool enabled = g_variant_get_boolean(p);

        ctrl->getToolController().setToolDrawingType(enabled ? type : DRAWING_TYPE_DEFAULT);
    }
};

template <>
struct ActionProperties<Action::TOOL_DRAW_SHAPE_RECOGNIZER>: ActionPropDrawingTypes<DRAWING_TYPE_SHAPE_RECOGNIZER> {};
template <>
struct ActionProperties<Action::TOOL_DRAW_COORDINATE_SYSTEM>: ActionPropDrawingTypes<DRAWING_TYPE_COORDINATE_SYSTEM> {};
template <>
struct ActionProperties<Action::TOOL_DRAW_SPLINE>: ActionPropDrawingTypes<DRAWING_TYPE_SPLINE> {};

/*
 * Each shape kind has a boolean-state action selecting the Shape tool with that kind. Checked while the Shape tool is
 * active with that kind; unchecking it keeps it checked (it is a tool choice, not a toggle).
 */
template <ShapeToolKind kind>
struct ActionPropShapeKind {
    using state_type = bool;
    static state_type initialState(Control* ctrl) {
        auto* h = ctrl->getToolHandler();
        return h->getToolType() == TOOL_SHAPE && h->getShapeKind() == kind;
    }
    static void callback(GSimpleAction*, GVariant* p, Control* ctrl) {
        if (g_variant_get_boolean(p)) {
            // Updates the states of all shape kind actions
            ctrl->getToolController().selectShapeTool(kind);
        } else {
            // Unchecking a kind does not leave the tool: keep the states as they are
            ctrl->getToolController().updateShapeKindActions();
        }
    }
};

template <>
struct ActionProperties<Action::TOOL_DRAW_RECTANGLE>: ActionPropShapeKind<ShapeToolKind::Rectangle> {};
template <>
struct ActionProperties<Action::TOOL_DRAW_DIAMOND>: ActionPropShapeKind<ShapeToolKind::Diamond> {};
template <>
struct ActionProperties<Action::TOOL_DRAW_ELLIPSE>: ActionPropShapeKind<ShapeToolKind::Ellipse> {};
template <>
struct ActionProperties<Action::TOOL_DRAW_LINE>: ActionPropShapeKind<ShapeToolKind::Line> {};
template <>
struct ActionProperties<Action::TOOL_DRAW_ARROW>: ActionPropShapeKind<ShapeToolKind::Arrow> {};
template <>
struct ActionProperties<Action::TOOL_DRAW_DOUBLE_ARROW>: ActionPropShapeKind<ShapeToolKind::DoubleArrow> {};

template <>
struct ActionProperties<Action::SETSQUARE> {
    using state_type = bool;
    static constexpr state_type initialState(Control*) { return false; }
    static void callback(GSimpleAction* ga, GVariant*, Control* ctrl) {
        // Only one GeometryTool is activated at a time
        ctrl->getActionDatabase()->setActionState(Action::COMPASS, false);
        g_simple_action_set_state(ga, makeGVariant(ctrl->toggleSetsquare()));
    }
};

template <>
struct ActionProperties<Action::COMPASS> {
    using state_type = bool;
    static constexpr state_type initialState(Control*) { return false; }
    static void callback(GSimpleAction* ga, GVariant*, Control* ctrl) {
        // Only one GeometryTool is activated at a time
        ctrl->getActionDatabase()->setActionState(Action::SETSQUARE, false);
        g_simple_action_set_state(ga, makeGVariant(ctrl->toggleCompass()));
    }
};

// Pen submenu
template <>
struct ActionProperties<Action::TOOL_PEN_SIZE> {
    using state_type = ToolSize;
    using parameter_type = state_type;
    static state_type initialState(Control* ctrl) { return ctrl->getToolHandler()->getPenSize(); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        ToolSize size = getGVariantValue<ToolSize>(p);
        xoj_assert(size < TOOL_SIZE_NONE);
        ctrl->getToolHandler()->setPenSize(size);
        ctrl->getStyleController().penSizeChanged();
    }
};

template <>
struct ActionProperties<Action::TOOL_PEN_LINE_STYLE> {
    static constexpr bool editsDocumentWhenSelectedOrText = true;
    using state_type = const std::string&;
    using parameter_type = state_type;
    static std::string initialState(Control* ctrl) {
        return ctrl->getStyleController().getLineStyleToSelect().value_or("none");
    }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        const char* styleName = g_variant_get_string(p, nullptr);
        ctrl->getStyleController().setLineStyle(styleName);
    }
};

template <>
struct ActionProperties<Action::TOOL_PEN_FILL> {
    using state_type = bool;
    static state_type initialState(Control* ctrl) { return ctrl->getToolHandler()->getTool(TOOL_PEN).getFill(); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        bool enabled = g_variant_get_boolean(p);
        ctrl->getToolHandler()->setPenFillEnabled(enabled);
    }
};

template <>
struct ActionProperties<Action::TOOL_PEN_FILL_OPACITY> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        ctrl->getStyleDialogs().selectAlpha(OPACITY_FILL_PEN);
    }
};
// Eraser submenu
template <>
struct ActionProperties<Action::TOOL_ERASER_SIZE> {
    using state_type = ToolSize;
    using parameter_type = state_type;
    static state_type initialState(Control* ctrl) { return ctrl->getToolHandler()->getEraserSize(); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        ToolSize size = getGVariantValue<ToolSize>(p);
        xoj_assert(size < TOOL_SIZE_NONE);
        ctrl->getToolHandler()->setEraserSize(size);
        ctrl->getStyleController().eraserSizeChanged();
    }
};

template <>
struct ActionProperties<Action::TOOL_ERASER_TYPE> {
    using state_type = EraserType;
    using parameter_type = state_type;
    static state_type initialState(Control* ctrl) { return ctrl->getToolHandler()->getEraserType(); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        EraserType type = getGVariantValue<EraserType>(p);
        ctrl->getStyleController().setEraserType(type);
    }
};

// Highlighter submenu
template <>
struct ActionProperties<Action::TOOL_HIGHLIGHTER_SIZE> {
    using state_type = ToolSize;
    using parameter_type = state_type;
    static state_type initialState(Control* ctrl) { return ctrl->getToolHandler()->getHighlighterSize(); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        ToolSize size = getGVariantValue<ToolSize>(p);
        xoj_assert(size < TOOL_SIZE_NONE);
        ctrl->getToolHandler()->setHighlighterSize(size);
        ctrl->getStyleController().highlighterSizeChanged();
    }
};

template <>
struct ActionProperties<Action::TOOL_HIGHLIGHTER_FILL> {
    using state_type = bool;
    static state_type initialState(Control* ctrl) {
        return ctrl->getToolHandler()->getTool(TOOL_HIGHLIGHTER).getFill();
    }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        bool enabled = g_variant_get_boolean(p);
        ctrl->getToolHandler()->setHighlighterFillEnabled(enabled);
    }
};

template <>
struct ActionProperties<Action::TOOL_HIGHLIGHTER_FILL_OPACITY> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        ctrl->getStyleDialogs().selectAlpha(OPACITY_FILL_HIGHLIGHTER);
    }
};

template <>
struct ActionProperties<Action::TOOL_SELECT_PDF_TEXT_MARKER_OPACITY> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        ctrl->getStyleDialogs().selectAlpha(OPACITY_SELECT_PDF_TEXT_MARKER);
    }
};

template <>
struct ActionProperties<Action::TOGGLE_TOUCH_DRAWING> {
    using state_type = bool;
    static state_type initialState(Control* ctrl) { return ctrl->getSettings()->getTouchDrawingEnabled(); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        bool enabled = g_variant_get_boolean(p);
        ctrl->getSettings()->setTouchDrawingEnabled(enabled);
    }
};

template <>
struct ActionProperties<Action::SELECT_FONT> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getStyleDialogs().showFontDialog(); }
};

template <>
struct ActionProperties<Action::FONT> {
    static constexpr bool editsDocumentWhenSelectedOrText = true;
    using state_type = const std::string&;
    using parameter_type = state_type;
    static std::string initialState(Control* ctrl) { return ctrl->getSettings()->getFont().asString(); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        ctrl->getStyleController().fontChanged(XojFont(g_variant_get_string(p, nullptr)));
    }
};

template <>
struct ActionProperties<Action::TEXT_ALIGNMENT> {
    static constexpr bool editsDocumentWhenSelectedOrText = true;
    using state_type = TextAlignment::Value;
    using parameter_type = state_type;
    static state_type initialState(Control* ctrl) { return ctrl->getToolHandler()->getTextAlignment(); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        TextAlignment al = getGVariantValue<TextAlignment::Value>(p);
        ctrl->getToolHandler()->setTextAlignment(al);
        if (auto* te = ctrl->getTextEditor(); te) {
            te->setAlignment(al);
        }
        ctrl->getStyleBarController()->notifyChanged();
    }
};

template <>
struct ActionProperties<Action::TEXT_JUSTIFY> {
    static constexpr bool editsDocumentWhenSelectedOrText = true;
    using state_type = bool;
    static state_type initialState(Control* ctrl) { return ctrl->getToolHandler()->getTextJustify(); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        bool justify = g_variant_get_boolean(p);
        ctrl->getToolHandler()->setTextJustify(justify);
        if (auto* te = ctrl->getTextEditor(); te) {
            te->setJustify(justify);
        }
        ctrl->getStyleBarController()->notifyChanged();
    }
};

template <>
struct ActionProperties<Action::TEXT_BOLD> {
    static constexpr bool editsDocumentWhenSelectedOrText = true;
    using state_type = bool;
    static constexpr state_type initialState(Control*) { return false; }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        const bool bold = g_variant_get_boolean(p);
        if (auto* te = ctrl->getTextEditor(); te) {
            te->setBold(bold);
        } else if (ctrl->getToolHandler()->toolbarCanvasTool().formatsNewText()) {
            // Idle Text tool: the formatting the next new text box starts with
            ctrl->getToolHandler()->setTextDefaultBold(bold);
            ctrl->getStyleController().syncTextDefaultActions();
            ctrl->getStyleBarController()->notifyChanged();
        }
    }
};

template <>
struct ActionProperties<Action::TEXT_ITALIC> {
    static constexpr bool editsDocumentWhenSelectedOrText = true;
    using state_type = bool;
    static constexpr state_type initialState(Control*) { return false; }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        const bool italic = g_variant_get_boolean(p);
        if (auto* te = ctrl->getTextEditor(); te) {
            te->setItalic(italic);
        } else if (ctrl->getToolHandler()->toolbarCanvasTool().formatsNewText()) {
            ctrl->getToolHandler()->setTextDefaultItalic(italic);
            ctrl->getStyleController().syncTextDefaultActions();
            ctrl->getStyleBarController()->notifyChanged();
        }
    }
};

template <Text::InlineAttribute attribute>
struct TextAttributeActionProperties {
    static constexpr bool editsDocumentWhenSelectedOrText = true;
    using state_type = bool;
    static constexpr state_type initialState(Control*) { return false; }
    static void callback(GSimpleAction*, GVariant* p, Control* ctrl) {
        const bool enabled = g_variant_get_boolean(p);
        if (auto* editor = ctrl->getTextEditor(); editor) {
            // The editor updates all toggle states, including the opposite script.
            editor->setAttribute(attribute, enabled);
        } else if (ctrl->getToolHandler()->toolbarCanvasTool().formatsNewText()) {
            // Idle Text tool: the formatting the next new text box starts with. Superscript and subscript exclude
            // each other: sync every toggle, including the opposite script.
            ctrl->getToolHandler()->setTextDefaultAttribute(attribute, enabled);
            ctrl->getStyleController().syncTextDefaultActions();
            ctrl->getStyleBarController()->notifyChanged();
        }
    }
};

template <>
struct ActionProperties<Action::TEXT_UNDERLINE>: TextAttributeActionProperties<Text::UNDERLINE> {};

template <>
struct ActionProperties<Action::TEXT_STRIKETHROUGH>: TextAttributeActionProperties<Text::STRIKETHROUGH> {};

template <>
struct ActionProperties<Action::TEXT_SUPERSCRIPT>: TextAttributeActionProperties<Text::SUPERSCRIPT> {};

template <>
struct ActionProperties<Action::TEXT_SUBSCRIPT>: TextAttributeActionProperties<Text::SUBSCRIPT> {};

/// Only while a text is edited: enabled and disabled by the editor
template <>
struct ActionProperties<Action::TEXT_HIGHLIGHT> {
    static constexpr bool editsDocumentWhenSelectedOrText = true;
    using state_type = bool;
    static constexpr state_type initialState(Control*) { return false; }
    static constexpr bool initiallyEnabled(Control*) { return false; }
    static void callback(GSimpleAction*, GVariant* p, Control* ctrl) {
        if (auto* editor = ctrl->getTextEditor(); editor) {
            editor->setHighlighted(g_variant_get_boolean(p));
        }
    }
};

template <>
struct ActionProperties<Action::AUDIO_RECORD> {
    static constexpr bool requiresUserAction = true;
    using state_type = bool;
    static constexpr state_type initialState(Control*) { return false; }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
#ifdef ENABLE_AUDIO
        if (!ctrl->audioController) {
            g_warning("Audio has been disabled");
            return;
        }
        bool enabled = g_variant_get_boolean(p);
        bool success = false;
        if (enabled) {
            success = ctrl->getAudioController()->startRecording();
        } else {
            success = ctrl->getAudioController()->stopRecording();
        }

        if (success) {
            g_simple_action_set_state(ga, p);
        } else {
            g_simple_action_set_state(ga, g_variant_new_boolean(!enabled));
            Util::execInUiThread([win = ctrl->getGtkWindow()]() {
                XojMsgBox::showErrorToUser(win, _("Recorder could not be started."));
            });
        }
#else
        g_warning("Audio has been disabled at compile time");
#endif
    }
};
template <>
struct ActionProperties<Action::AUDIO_PAUSE_PLAYBACK> {
    using state_type = bool;
    static constexpr state_type initialState(Control*) { return false; }
    static constexpr bool initiallyEnabled(Control*) { return false; }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
#ifdef ENABLE_AUDIO
        if (!ctrl->audioController) {
            g_warning("Audio has been disabled");
            return;
        }
        g_simple_action_set_state(ga, p);
        bool enabled = g_variant_get_boolean(p);
        if (enabled) {
            ctrl->getAudioController()->pausePlayback();
        } else {
            ctrl->getAudioController()->continuePlayback();
        }
#else
        g_warning("Audio has been disabled at compile time");
#endif
    }
};

template <>
struct ActionProperties<Action::AUDIO_SEEK_FORWARDS> {
    static constexpr bool initiallyEnabled(Control*) { return false; }
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
#ifdef ENABLE_AUDIO
        if (!ctrl->audioController) {
            g_warning("Audio has been disabled");
            return;
        }
        ctrl->getAudioController()->seekForwards();
#else
        g_warning("Audio has been disabled at compile time");
#endif
    }
};

template <>
struct ActionProperties<Action::AUDIO_SEEK_BACKWARDS> {
    static constexpr bool initiallyEnabled(Control*) { return false; }
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
#ifdef ENABLE_AUDIO
        if (!ctrl->audioController) {
            g_warning("Audio has been disabled");
            return;
        }
        ctrl->getAudioController()->seekBackwards();
#else
        g_warning("Audio has been disabled at compile time");
#endif
    }
};

template <>
struct ActionProperties<Action::AUDIO_STOP_PLAYBACK> {
    static constexpr bool initiallyEnabled(Control*) { return false; }
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
#ifdef ENABLE_AUDIO
        if (!ctrl->audioController) {
            g_warning("Audio has been disabled");
            return;
        }
        ctrl->getAudioController()->stopPlayback();
#else
        g_warning("Audio has been disabled at compile time");
#endif
    }
};


/** Plugin menu **/
template <>
struct ActionProperties<Action::PLUGIN_MANAGER> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->pluginController->showPluginManager(); }
};


/** Help menu **/
template <>
struct ActionProperties<Action::HELP> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { XojMsgBox::showHelp(ctrl->getGtkWindow()); }
};

template <>
struct ActionProperties<Action::DEMO> {
    static constexpr bool requiresUserAction = true;  // Starts a program
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->showGtkDemo(); }
};

template <>
struct ActionProperties<Action::ABOUT> {
    using app_namespace = std::true_type;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->showAbout(); }
};


/** Generic tool config, for the toolbars **/
template <>
struct ActionProperties<Action::TOOL_SIZE> {
    static constexpr bool editsDocumentWhenSelectedOrText = true;
    using state_type = ToolSize;
    using parameter_type = state_type;
    static state_type initialState(Control* ctrl) {
        bool sizeEnable = ctrl->getToolHandler()->hasCapability(TOOL_CAP_SIZE);
        return sizeEnable ? ctrl->getToolHandler()->getActiveTool()->getSize() : TOOL_SIZE_NONE;
    }
    static bool initiallyEnabled(Control* ctrl) { return ctrl->getToolHandler()->hasCapability(TOOL_CAP_SIZE); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        ToolSize size = getGVariantValue<ToolSize>(p);
        xoj_assert(size < TOOL_SIZE_NONE);
        ctrl->getStyleController().setToolSize(size);
    }
};

template <>
struct ActionProperties<Action::TOOL_FILL> {
    static constexpr bool editsDocumentWhenSelectedOrText = true;
    using state_type = bool;
    static state_type initialState(Control* ctrl) {
        return ctrl->getToolHandler()->hasCapability(TOOL_CAP_FILL) &&
               ctrl->getToolHandler()->getActiveTool()->getFill();
    }
    static bool initiallyEnabled(Control* ctrl) { return ctrl->getToolHandler()->hasCapability(TOOL_CAP_FILL); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        bool enabled = g_variant_get_boolean(p);
        ctrl->getStyleController().setFill(enabled);
    }
};

template <>
struct ActionProperties<Action::TOOL_FILL_OPACITY> {
    static bool initiallyEnabled(Control* ctrl) {
        return ctrl->getToolHandler()->getFillOpacityFeature() != OPACITY_NONE;
    }
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        if (auto feature = ctrl->getToolHandler()->getFillOpacityFeature(); feature != OPACITY_NONE) {
            ctrl->getStyleDialogs().selectAlpha(feature);
        }
    }
};

template <>
struct ActionProperties<Action::TOOL_COLOR> {
    static constexpr bool editsDocumentWhenSelectedOrText = true;
    using state_type = Color;
    using parameter_type = state_type;
    static state_type initialState(Control* ctrl) {
        bool enable = ctrl->getToolHandler()->hasCapability(TOOL_CAP_COLOR);
        return enable ? ctrl->getToolHandler()->getActiveTool()->getColor() : Colors::black;
    }
    static bool initiallyEnabled(Control* ctrl) { return ctrl->getToolHandler()->hasCapability(TOOL_CAP_COLOR); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        ctrl->getToolHandler()->setColor(getGVariantValue<Color>(p), true);
    }
};

template <>
struct ActionProperties<Action::SELECT_COLOR> {
    static bool initiallyEnabled(Control* ctrl) { return ctrl->getToolHandler()->hasCapability(TOOL_CAP_COLOR); }
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getStyleDialogs().showColorChooserDialog(); }
};

template <>
struct ActionProperties<Action::PICK_COLOR> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getStyleDialogs().beginColorPick(); }
};

// Layers
template <>
struct ActionProperties<Action::LAYER_SHOW_ALL> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getLayerController()->showAllLayer(); }
};
template <>
struct ActionProperties<Action::LAYER_HIDE_ALL> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getLayerController()->hideAllLayer(); }
};

template <>
struct ActionProperties<Action::LAYER_NEW_ABOVE_CURRENT> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getLayerController()->addNewLayer(false); }
};

template <>
struct ActionProperties<Action::LAYER_NEW_BELOW_CURRENT> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getLayerController()->addNewLayer(true); }
};

template <>
struct ActionProperties<Action::LAYER_COPY> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getLayerController()->copyCurrentLayer(); }
};

template <>
struct ActionProperties<Action::LAYER_MOVE_UP> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        ctrl->getLayerController()->moveCurrentLayer(true);
    }
};

template <>
struct ActionProperties<Action::LAYER_MOVE_DOWN> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        ctrl->getLayerController()->moveCurrentLayer(false);
    }
};

template <>
struct ActionProperties<Action::LAYER_DELETE> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) { ctrl->getLayerController()->deleteCurrentLayer(); }
};

template <>
struct ActionProperties<Action::LAYER_MERGE_DOWN> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        ctrl->getLayerController()->mergeCurrentLayerDown();
    }
};

template <>
struct ActionProperties<Action::LAYER_RENAME> {
    static constexpr bool editsDocument = true;
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        xoj::popup::PopupWindowWrapper<RenameLayerDialog> dialog(ctrl->getGladeSearchPath(), ctrl->getLayerController(),
                                                                 ctrl->getLayerController()->getCurrentLayerId());
        dialog.show(ctrl->getGtkWindow());
    }
};

template <>
struct ActionProperties<Action::LAYER_GOTO_NEXT> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        PageRef p = ctrl->getCurrentPage();
        auto layer = p->getSelectedLayerId();
        if (layer < p->getLayerCount()) {
            ctrl->getLayerController()->switchToLay(p, layer + 1, true);
        }
    }
};
template <>
struct ActionProperties<Action::LAYER_GOTO_PREVIOUS> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        PageRef p = ctrl->getCurrentPage();
        auto layer = p->getSelectedLayerId();
        if (layer > 0) {
            ctrl->getLayerController()->switchToLay(p, layer - 1, true);
        }
    }
};
template <>
struct ActionProperties<Action::LAYER_GOTO_TOP> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        PageRef p = ctrl->getCurrentPage();
        ctrl->getLayerController()->switchToLay(p, p->getLayerCount(), true);
    }
};
template <>
struct ActionProperties<Action::LAYER_ACTIVE> {
    using state_type = Layer::Index;
    using parameter_type = state_type;
    static state_type initialState(Control* ctrl) { return ctrl->getLayerController()->getCurrentLayerId(); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        Layer::Index max = ctrl->getLayerController()->getLayerCount();
        Layer::Index current = ctrl->getLayerController()->getCurrentLayerId();
        Layer::Index n = getGVariantValue<Layer::Index>(p);
        if (n != current && n <= max) {
            auto* layers = ctrl->getLayerController();
            layers->switchToLay(layers->getCurrentPage(), n);  // Will set the right state for this action
        }
    }
};

template <>
struct ActionProperties<Action::POSITION_HIGHLIGHTING> {
    using state_type = bool;
    static state_type initialState(Control* ctrl) { return ctrl->getSettings()->isHighlightPosition(); }
    static void callback(GSimpleAction* ga, GVariant* p, Control* ctrl) {
        g_simple_action_set_state(ga, p);
        bool enable = g_variant_get_boolean(p);
        ctrl->getSettings()->setHighlightPosition(enable);
    }
};

template <>
struct ActionProperties<Action::COMMAND_PALETTE> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        if (auto* win = ctrl->getWindow()) {
            win->openCommandPalette();
        }
    }
};

template <>
struct ActionProperties<Action::SHOW_SHORTCUTS> {
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        if (auto* win = ctrl->getWindow()) {
            win->openShortcutSheet();
        }
    }
};

template <>
struct ActionProperties<Action::MAIN_MENU> {
    static constexpr const char* accelerators[] = {"<Ctrl><Shift>m", nullptr};
    static void callback(GSimpleAction*, GVariant*, Control* ctrl) {
        if (auto* win = ctrl->getWindow()) {
            win->openMainMenu();
        }
    }
};
