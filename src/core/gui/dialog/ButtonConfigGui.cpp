#include "ButtonConfigGui.h"

#include <algorithm>  // for find
#include <array>      // for array
#include <cstddef>    // for size_t
#include <memory>     // for allocator, allocator_trai...
#include <optional>   // for optional, nullopt
#include <utility>    // for pair

#include <adwaita.h>
#include <gdk/gdk.h>      // for GdkRGBA
#include <gio/gio.h>      // for GListStore
#include <glib-object.h>  // for G_DECLARE_FINAL_TYPE

#include "control/DeviceListHelper.h"       // for InputDevice, getDeviceList
#include "control/ShapeToolKind.h"          // for ShapeToolKind, getShapeToolKindSpec
#include "control/canvastool/CanvasTool.h"  // for CanvasTool
#include "control/settings/ButtonConfig.h"  // for ButtonConfig
#include "control/settings/Settings.h"      // for Settings
#include "gui/Builder.h"
#include "util/Color.h"  // for GdkRGBA_to_argb, rgb_to_G...
#include "util/i18n.h"   // for _
#include "util/raii/GObjectSPtr.h"

class GladeSearchpath;

constexpr auto UI_FILE = "settingsButtonConfig.ui";
constexpr auto UI_WIDGET_NAME = "mainRow";

namespace {

#define XOJ_TYPE_TOOL_ITEM (xoj_tool_item_get_type())
G_DECLARE_FINAL_TYPE(XojToolItem, xoj_tool_item, XOJ, TOOL_ITEM, GObject)

struct _XojToolItem {
    GObject parent_instance;
    gchar* iconName;
    gchar* label;
    gchar* toolId;    ///< empty: "don't change"
    gchar* toolName;  ///< What it is called by its plugin, without any addition
    bool gone;        ///< There is no tool with this id (now)
};

G_DEFINE_FINAL_TYPE(XojToolItem, xoj_tool_item, G_TYPE_OBJECT)

static void xoj_tool_item_finalize(GObject* obj) {
    auto* self = XOJ_TOOL_ITEM(obj);
    g_free(self->iconName);
    g_free(self->label);
    g_free(self->toolId);
    g_free(self->toolName);
    G_OBJECT_CLASS(xoj_tool_item_parent_class)->finalize(obj);
}

static void xoj_tool_item_class_init(XojToolItemClass* klass) {
    G_OBJECT_CLASS(klass)->finalize = xoj_tool_item_finalize;
}

static void xoj_tool_item_init(XojToolItem* self) {
    self->iconName = nullptr;
    self->label = nullptr;
    self->toolId = nullptr;
    self->toolName = nullptr;
    self->gone = false;
}

static xoj::util::GObjectSPtr<XojToolItem> xoj_tool_item_new(const char* iconName, const char* label,
                                                             const char* toolId, const char* toolName, bool gone) {
    auto* item = XOJ_TOOL_ITEM(g_object_new(XOJ_TYPE_TOOL_ITEM, nullptr));
    item->iconName = g_strdup(iconName);
    item->label = g_strdup(label);
    item->toolId = g_strdup(toolId);
    item->toolName = g_strdup(toolName);
    item->gone = gone;
    return xoj::util::GObjectSPtr<XojToolItem>(item, xoj::util::adopt);
}

/// @param icon the name of an icon, or the path of an image
static void showIcon(GtkImage* image, const char* icon) {
    if (g_path_is_absolute(icon)) {
        gtk_image_set_from_file(image, icon);
    } else {
        gtk_image_set_from_icon_name(image, icon);
    }
}

static void setupToolListItem(GtkSignalListItemFactory*, GtkListItem* listItem, gpointer) {
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget* icon = gtk_image_new();
    GtkWidget* label = gtk_label_new(nullptr);
    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_box_append(GTK_BOX(box), icon);
    gtk_box_append(GTK_BOX(box), label);
    gtk_list_item_set_child(listItem, box);
}

static void bindToolListItem(GtkSignalListItemFactory*, GtkListItem* listItem, gpointer) {
    auto* item = XOJ_TOOL_ITEM(gtk_list_item_get_item(listItem));
    GtkWidget* box = gtk_list_item_get_child(listItem);
    GtkWidget* icon = gtk_widget_get_first_child(box);
    GtkWidget* label = gtk_widget_get_next_sibling(icon);
    showIcon(GTK_IMAGE(icon), item->iconName);
    gtk_label_set_text(GTK_LABEL(label), item->label);
}

/// The drawing types a button can set, in the order of the drawing type combo row
constexpr std::array<DrawingType, 5> BUTTON_DRAWING_TYPES{DRAWING_TYPE_DONT_CHANGE, DRAWING_TYPE_DEFAULT,
                                                          DRAWING_TYPE_COORDINATE_SYSTEM, DRAWING_TYPE_SHAPE_RECOGNIZER,
                                                          DRAWING_TYPE_SPLINE};

guint drawingTypeToIndex(DrawingType type) {
    auto it = std::find(BUTTON_DRAWING_TYPES.begin(), BUTTON_DRAWING_TYPES.end(), type);
    // A former shape drawing type (settings migrate it, but be safe) shows as "don't change"
    return it == BUTTON_DRAWING_TYPES.end() ? 0U : static_cast<guint>(it - BUTTON_DRAWING_TYPES.begin());
}

DrawingType indexToDrawingType(guint index) {
    return index < BUTTON_DRAWING_TYPES.size() ? BUTTON_DRAWING_TYPES[index] : DRAWING_TYPE_DONT_CHANGE;
}

}  // namespace

ButtonConfigGui::ToolSizeIndexMap ButtonConfigGui::toolSizeIndexMap = {{0, TOOL_SIZE_NONE},  {1, TOOL_SIZE_VERY_FINE},
                                                                       {2, TOOL_SIZE_FINE},  {3, TOOL_SIZE_MEDIUM},
                                                                       {4, TOOL_SIZE_THICK}, {5, TOOL_SIZE_VERY_THICK}};

std::string ButtonConfigGui::toolSizeToLabel(ToolSize size) {
    switch (size) {
        case TOOL_SIZE_NONE:
            return _("Thickness - don't change");
        case TOOL_SIZE_VERY_FINE:
            return _("Very thin");
        case TOOL_SIZE_FINE:
            return _("Thin");
        case TOOL_SIZE_MEDIUM:
            return _("Medium");
        case TOOL_SIZE_THICK:
            return _("Thick");
        case TOOL_SIZE_VERY_THICK:
            return _("Very thick");
        default:
            return "";
    }
}

ButtonConfigGui::ButtonConfigGui(GladeSearchpath* gladeSearchPath, GtkWidget* group, Settings* settings,
                                 xoj::canvastool::CanvasToolRegistry& tools, unsigned int button, bool withDevice,
                                 const char* title):
        settings(settings), tools(tools), button(button), withDevice(withDevice), iconNameHelper(settings) {
    Builder builder(gladeSearchPath, UI_FILE);

    this->cbDevice = builder.get("cbDevice");
    this->cbDisableDrawing = builder.get("cbDisableDrawing");
    this->imgTool = builder.get("imgTool");
    this->mainRow = builder.get(UI_WIDGET_NAME);

    if (withDevice) {
        xoj::util::GObjectSPtr<GtkStringList> devModel(gtk_string_list_new(nullptr), xoj::util::adopt);
        gtk_string_list_append(devModel.get(), _("No device"));

        this->deviceList = DeviceListHelper::getDeviceList(this->settings, true);
        for (InputDevice const& dev: this->deviceList) {
            std::string txt = dev.getName() + " (" + dev.getType() + ")";
            gtk_string_list_append(devModel.get(), txt.c_str());
        }
        // The device which is set is listed also if it is not connected: else it could not be kept
        const std::string& current = this->settings->getButtonConfig(button)->device;
        if (!current.empty() && std::none_of(this->deviceList.begin(), this->deviceList.end(),
                                             [&](const InputDevice& dev) { return dev.getName() == current; })) {
            this->deviceList.emplace_back(current, GDK_SOURCE_TOUCHSCREEN);
            gtk_string_list_append(devModel.get(), FS(_F("{1} (not connected)") % current).c_str());
        }
        adw_combo_row_set_model(ADW_COMBO_ROW(this->cbDevice), G_LIST_MODEL(devModel.get()));
    }

    this->cbTool = builder.get("cbTool");
    xoj::util::GObjectSPtr<GtkListItemFactory> factory(gtk_signal_list_item_factory_new(), xoj::util::adopt);
    g_signal_connect(factory.get(), "setup", G_CALLBACK(setupToolListItem), nullptr);
    g_signal_connect(factory.get(), "bind", G_CALLBACK(bindToolListItem), nullptr);
    adw_combo_row_set_factory(ADW_COMBO_ROW(this->cbTool), factory.get());
    g_signal_connect(cbTool, "notify::selected", G_CALLBACK(&cbSelectCallback), this);

    this->cbThickness = builder.get("cbThickness");
    {
        xoj::util::GObjectSPtr<GtkStringList> thicknessModel(gtk_string_list_new(nullptr), xoj::util::adopt);
        for (auto const& size: toolSizeIndexMap) {
            gtk_string_list_append(thicknessModel.get(), toolSizeToLabel(size.second).c_str());
        }
        adw_combo_row_set_model(ADW_COMBO_ROW(cbThickness), G_LIST_MODEL(thicknessModel.get()));
    }
    adw_combo_row_set_selected(ADW_COMBO_ROW(cbThickness), 0);

    this->colorButton = builder.get("colorButton");

    this->cbColor = builder.get("cbColor");
    {
        xoj::util::GObjectSPtr<GtkStringList> colorModel(gtk_string_list_new(nullptr), xoj::util::adopt);
        // 0: don't change
        gtk_string_list_append(colorModel.get(), _("Color - don't change"));
        // 1: custom color
        gtk_string_list_append(colorModel.get(), _("Custom color"));
        adw_combo_row_set_model(ADW_COMBO_ROW(this->cbColor), G_LIST_MODEL(colorModel.get()));
    }
    adw_combo_row_set_selected(ADW_COMBO_ROW(this->cbColor), 0);
    g_signal_connect(cbColor, "notify::selected", G_CALLBACK(&cbColorCallback), this);

    this->cbDrawingType = builder.get("cbDrawingType");
    {
        xoj::util::GObjectSPtr<GtkStringList> drawingModel(gtk_string_list_new(nullptr), xoj::util::adopt);
        // Same order as BUTTON_DRAWING_TYPES. Shapes (line, rectangle, ...) are drawn with the Shape tool.
        gtk_string_list_append(drawingModel.get(), _("Drawing Type - don't change"));
        gtk_string_list_append(drawingModel.get(), _("Normal drawing"));
        gtk_string_list_append(drawingModel.get(), _("Draw Coordinate System"));
        gtk_string_list_append(drawingModel.get(), _("Shape Recognizer"));
        gtk_string_list_append(drawingModel.get(), _("Draw Spline"));
        adw_combo_row_set_model(ADW_COMBO_ROW(this->cbDrawingType), G_LIST_MODEL(drawingModel.get()));
    }

    this->cbShapeKind = builder.get("cbShapeKind");
    {
        xoj::util::GObjectSPtr<GtkStringList> shapeModel(gtk_string_list_new(nullptr), xoj::util::adopt);
        // 0: use the toolbar Shape tool's kind, then the kinds in ShapeToolKind order
        gtk_string_list_append(shapeModel.get(), _("Shape - don't change"));
        for (size_t i = 0; i < SHAPE_TOOL_KIND_COUNT; ++i) {
            gtk_string_list_append(shapeModel.get(), _(getShapeToolKindSpec(static_cast<ShapeToolKind>(i)).label));
        }
        adw_combo_row_set_model(ADW_COMBO_ROW(this->cbShapeKind), G_LIST_MODEL(shapeModel.get()));
    }

    // Values in .ui file!
    this->cbEraserType = builder.get("cbEraserType");

    // Possible values are defined in the .ui file
    this->cbStrokeType = builder.get("cbStrokeType");

    // Layout: single configurations (default tool, touch) list their rows directly in the group. Buttons are
    // collapsed in an expander row whose subtitle summarizes the chosen tool.
    auto* prefGroup = ADW_PREFERENCES_GROUP(group);
    const bool inlineRows = title == nullptr;
    GtkWidget* rows[] = {cbDevice,      cbDisableDrawing, cbTool,       cbThickness, cbColor,
                         cbDrawingType, cbShapeKind,      cbEraserType, cbStrokeType};
    if (inlineRows) {
        for (GtkWidget* row: rows) {
            if (!withDevice && (row == cbDevice || row == cbDisableDrawing)) {
                continue;
            }
            adw_preferences_group_add(prefGroup, row);
        }
        this->mainRow = nullptr;  // not part of the layout; destroyed together with the builder
        this->imgTool = nullptr;
    } else {
        auto* expander = ADW_EXPANDER_ROW(mainRow);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(mainRow), title);
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(mainRow), false);  // its subtitle may come from a plugin
        for (GtkWidget* row: rows) {
            if (!withDevice && (row == cbDevice || row == cbDisableDrawing)) {
                continue;
            }
            adw_expander_row_add_row(expander, row);
        }
        adw_preferences_group_add(prefGroup, mainRow);
    }

    if (!withDevice) {  // Not added to the layout: destroyed together with the builder
        this->cbDevice = nullptr;
        this->cbDisableDrawing = nullptr;
    }

    loadSettings();
    this->listening = tools.listen(*this);
}

void ButtonConfigGui::listTools(const std::string& selectedId, const std::string& name) {
    xoj::util::GObjectSPtr<GListStore> typeModel(g_list_store_new(XOJ_TYPE_TOOL_ITEM), xoj::util::adopt);
    guint selected = 0;
    bool found = selectedId.empty();

    auto append = [&](const char* icon, const std::string& label, const std::string& id, const std::string& toolName,
                      bool gone) {
        if (id == selectedId) {
            selected = g_list_model_get_n_items(G_LIST_MODEL(typeModel.get()));
            found = true;
        }
        auto item = xoj_tool_item_new(icon, label.c_str(), id.c_str(), toolName.c_str(), gone);
        g_list_store_append(typeModel.get(), item.get());
    };
    auto addTypeCB = [&](const char* icon, const char* label, ToolType type) {
        append(iconNameHelper.iconName(icon).c_str(), label, xoj::tool::builtinToolId(type), "", false);
    };

    addTypeCB("transparent", _("Tool - don't change"), TOOL_NONE);
    addTypeCB("tool-pencil", _("Pen"), TOOL_PEN);
    addTypeCB("tool-eraser", _("Eraser"), TOOL_ERASER);
    addTypeCB("tool-highlighter", _("Highlighter"), TOOL_HIGHLIGHTER);
    addTypeCB("tool-text", _("Text"), TOOL_TEXT);
    addTypeCB("draw-rect", _("Shape"), TOOL_SHAPE);
    addTypeCB("tool-image", _("Insert image"), TOOL_IMAGE);
    addTypeCB("laser-pointer", _("Laser Pointer - Pen"), TOOL_LASER_POINTER_PEN);
    addTypeCB("laser-pointer", _("Laser Pointer - Highlighter"), TOOL_LASER_POINTER_HIGHLIGHTER);
    addTypeCB("vertical-space", _("Vertical space"), TOOL_VERTICAL_SPACE);
    addTypeCB("select-lasso", _("Select region"), TOOL_SELECT_REGION);
    addTypeCB("select-rect", _("Select rectangle"), TOOL_SELECT_RECT);
    addTypeCB("select-multilayer-lasso", _("Select multi layer region"), TOOL_SELECT_MULTILAYER_REGION);
    addTypeCB("select-multilayer-rect", _("Select multi layer rect"), TOOL_SELECT_MULTILAYER_RECT);
    addTypeCB("hand", _("Hand"), TOOL_HAND);
    addTypeCB("select-pdf-text-ht", _("Select Text from pdf"), TOOL_SELECT_PDF_TEXT_LINEAR);
    addTypeCB("select-pdf-text-area", _("Select Area Text from pdf"), TOOL_SELECT_PDF_TEXT_RECT);
    addTypeCB("combo-selection", _("Smart Select"), TOOL_SMART_SELECT);

    for (const auto& tool: this->tools.getTools()) {
        if (tool->spec().type != TOOL_NONE) {
            continue;
        }
        const std::string toolName = *tool->spec().displayName ? tool->spec().displayName : tool->id();
        std::string icon = tool->presentation().icon;
        if (icon.empty()) {
            icon = iconNameHelper.iconName("transparent");
        }
        append(icon.c_str(), toolName, tool->id(), toolName, false);
    }
    if (!found) {
        const std::string toolName = name.empty() ? selectedId : name;
        append("dialog-warning-symbolic", FS(_F("{1} (not available)") % toolName), selectedId, toolName, true);
    }

    adw_combo_row_set_model(ADW_COMBO_ROW(this->cbTool), G_LIST_MODEL(typeModel.get()));
    adw_combo_row_set_selected(ADW_COMBO_ROW(this->cbTool), selected);
    enableDisableTools();
}

void ButtonConfigGui::listToolsAgain() {
    if (auto* item = XOJ_TOOL_ITEM(adw_combo_row_get_selected_item(ADW_COMBO_ROW(cbTool)))) {
        const std::string id = item->toolId;
        const std::string name = item->toolName;
        listTools(id, name);
    }
}

void ButtonConfigGui::toolAdded(const xoj::canvastool::CanvasTool&) { listToolsAgain(); }

void ButtonConfigGui::toolRemoved(const xoj::canvastool::CanvasTool&) { listToolsAgain(); }

void ButtonConfigGui::loadSettings() {
    ButtonConfig* cfg = settings->getButtonConfig(button);

    // select thickness in dropdown
    adw_combo_row_set_selected(ADW_COMBO_ROW(cbThickness), 0);
    for (auto const& size: toolSizeIndexMap) {
        if (size.second == cfg->size) {
            adw_combo_row_set_selected(ADW_COMBO_ROW(cbThickness), static_cast<guint>(size.first));
        }
    }

    GdkRGBA color = Util::rgb_to_GdkRGBA(cfg->color.value_or(Colors::black));
    gtk_color_dialog_button_set_rgba(GTK_COLOR_DIALOG_BUTTON(colorButton), &color);

    adw_combo_row_set_selected(ADW_COMBO_ROW(cbColor), cfg->color.has_value() ? 1 : 0);

    adw_combo_row_set_selected(ADW_COMBO_ROW(this->cbDrawingType), drawingTypeToIndex(cfg->drawingType));

    adw_combo_row_set_selected(ADW_COMBO_ROW(this->cbShapeKind),
                               cfg->shapeKind ? static_cast<guint>(*cfg->shapeKind) + 1U : 0U);

    if (cfg->eraserMode == ERASER_TYPE_DEFAULT) {
        adw_combo_row_set_selected(ADW_COMBO_ROW(cbEraserType), 1);
    } else if (cfg->eraserMode == ERASER_TYPE_WHITEOUT) {
        adw_combo_row_set_selected(ADW_COMBO_ROW(cbEraserType), 2);
    } else if (cfg->eraserMode == ERASER_TYPE_DELETE_STROKE) {
        adw_combo_row_set_selected(ADW_COMBO_ROW(cbEraserType), 3);
    } else {
        adw_combo_row_set_selected(ADW_COMBO_ROW(cbEraserType), 0);
    }

    adw_combo_row_set_selected(ADW_COMBO_ROW(cbStrokeType), static_cast<guint>(cfg->strokeType));

    if (withDevice) {
        adw_combo_row_set_selected(ADW_COMBO_ROW(cbDevice), 0);

        guint i = 1;
        for (InputDevice const& dev: this->deviceList) {
            if (cfg->device == dev.getName()) {
                adw_combo_row_set_selected(ADW_COMBO_ROW(cbDevice), i);
                break;
            }

            ++i;
        }

        adw_switch_row_set_active(ADW_SWITCH_ROW(cbDisableDrawing), cfg->disableDrawing);
    }

    listTools(cfg->toolId, cfg->toolName);
}

void ButtonConfigGui::saveSettings() {
    auto* item = XOJ_TOOL_ITEM(adw_combo_row_get_selected_item(ADW_COMBO_ROW(cbTool)));
    const std::string toolId = item ? item->toolId : "";
    const ToolType action = xoj::tool::builtinToolType(toolId);

    ButtonConfig* cfg = settings->getButtonConfig(button);
    cfg->setTool(toolId, item ? item->toolName : "");

    if (this->withDevice) {
        guint selectedDev = adw_combo_row_get_selected(ADW_COMBO_ROW(cbDevice));
        cfg->device = (selectedDev == 0 || selectedDev == GTK_INVALID_LIST_POSITION ||
                       selectedDev - 1 >= this->deviceList.size()) ?
                              "" :
                              this->deviceList[selectedDev - 1].getName();
        cfg->disableDrawing = adw_switch_row_get_active(ADW_SWITCH_ROW(cbDisableDrawing));
    }

    if (item && item->gone) {
        // What its rows would show is not known without the tool: its settings stay as they are
        settings->customSettingsChanged(SettingsGroup::Input);
        return;
    }

    int thickness = static_cast<int>(adw_combo_row_get_selected(ADW_COMBO_ROW(cbThickness)));
    if (toolSizeIndexMap.count(thickness) == 0) {
        cfg->size = TOOL_SIZE_NONE;
    } else {
        cfg->size = toolSizeIndexMap[thickness];
    }

    if (adw_combo_row_get_selected(ADW_COMBO_ROW(cbColor)) != 1) {
        cfg->color = std::nullopt;
    } else {
        const GdkRGBA* color = gtk_color_dialog_button_get_rgba(GTK_COLOR_DIALOG_BUTTON(colorButton));
        cfg->color = color ? Util::GdkRGBA_to_argb(*color) : Colors::black;
    }

    cfg->drawingType = indexToDrawingType(adw_combo_row_get_selected(ADW_COMBO_ROW(this->cbDrawingType)));

    const guint shapeKind = adw_combo_row_get_selected(ADW_COMBO_ROW(this->cbShapeKind));
    if (action == TOOL_SHAPE && shapeKind >= 1 && shapeKind <= SHAPE_TOOL_KIND_COUNT) {
        cfg->shapeKind = static_cast<ShapeToolKind>(shapeKind - 1);
    } else {
        cfg->shapeKind = std::nullopt;
    }

    guint eraserMode = adw_combo_row_get_selected(ADW_COMBO_ROW(this->cbEraserType));

    if (eraserMode == 1) {
        cfg->eraserMode = ERASER_TYPE_DEFAULT;
    } else if (eraserMode == 2) {
        cfg->eraserMode = ERASER_TYPE_WHITEOUT;
    } else if (eraserMode == 3) {
        cfg->eraserMode = ERASER_TYPE_DELETE_STROKE;
    } else {
        cfg->eraserMode = ERASER_TYPE_NONE;
    }

    cfg->strokeType = static_cast<StrokeType>(adw_combo_row_get_selected(ADW_COMBO_ROW(this->cbStrokeType)));

    settings->customSettingsChanged(SettingsGroup::Input);
}

void ButtonConfigGui::cbSelectCallback(GObject*, GParamSpec*, ButtonConfigGui* gui) { gui->enableDisableTools(); }

void ButtonConfigGui::cbColorCallback(GObject*, GParamSpec*, ButtonConfigGui* gui) { gui->enableDisableTools(); }

void ButtonConfigGui::enableDisableTools() {
    auto* item = XOJ_TOOL_ITEM(adw_combo_row_get_selected_item(ADW_COMBO_ROW(cbTool)));
    if (!item) {
        return;
    }
    const std::string toolId = item->toolId;
    const ToolType action = xoj::tool::builtinToolType(toolId);
    const auto* tool = this->tools.find(toolId);
    const unsigned int caps = tool ? tool->spec().capabilities : TOOL_CAP_NONE;

    gtk_widget_set_visible(cbThickness, (caps & TOOL_CAP_SIZE) != 0);
    gtk_widget_set_visible(cbColor, (caps & TOOL_CAP_COLOR) != 0);
    gtk_widget_set_visible(colorButton, adw_combo_row_get_selected(ADW_COMBO_ROW(cbColor)) == 1);
    gtk_widget_set_visible(cbDrawingType,
                           (action == TOOL_PEN || action == TOOL_HIGHLIGHTER) && (caps & TOOL_CAP_RECOGNIZER) != 0);
    gtk_widget_set_visible(cbShapeKind, action == TOOL_SHAPE);
    gtk_widget_set_visible(cbEraserType, action == TOOL_ERASER);
    // Of the application's tools, only the pen's line style is a button's setting
    gtk_widget_set_visible(cbStrokeType,
                           action == TOOL_PEN || (action == TOOL_NONE && (caps & TOOL_CAP_LINE_STYLE) != 0));
    adw_action_row_set_subtitle(ADW_ACTION_ROW(cbTool),
                                item->gone ? _("Its plugin may be off or removed. Until it is back, this button works "
                                               "like \"Tool - don't change\". The setting is kept.") :
                                             "");

    // Summarize the choice in the collapsed expander row
    if (mainRow) {
        adw_expander_row_set_subtitle(ADW_EXPANDER_ROW(mainRow), item->label);
        // TOOL_NONE has a transparent icon: the titles of all rows stay aligned
        showIcon(GTK_IMAGE(imgTool), item->iconName);
    }
}
