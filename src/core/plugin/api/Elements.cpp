/*
 * Xournal++
 *
 * Lua API, application library: the elements of the pages
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <cmath>
#include <cstring>
#include <memory>
#include <shared_mutex>
#include <sstream>
#include <unordered_set>

#include <gtk/gtk.h>
#include <stdint.h>

#include "control/Control.h"
#include "control/Tool.h"
#include "control/ToolEnums.h"         // for ToolSize, ToolType
#include "control/ToolHandler.h"       // for ToolHandler
#include "control/events/AppEvents.h"  // for AppEvents
#include "control/settings/Settings.h"
#include "control/tools/EditSelection.h"
#include "control/tools/ImageHandler.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "model/Document.h"
#include "model/Element.h"
#include "model/Font.h"
#include "model/Image.h"
#include "model/Link.h"
#include "model/SplineSegment.h"
#include "model/Stroke.h"
#include "model/StrokeStyle.h"
#include "model/Text.h"
#include "model/XojPage.h"  // IWYU pragma: keep for XojPage
#include "plugin/Plugin.h"
#include "undo/EditRecorder.h"  // for EditRecorder
#include "undo/ElementSteps.h"  // for insertText
#include "util/PathUtil.h"      // for fromGFilename
#include "util/i18n.h"          // for _
#include "util/safe_casts.h"    // for round_cast, as_signed, as_unsigned

#include "Common.h"
#include "Tables.h"

/*
 * Helper function used in the rest of this code to obtain elements from the document:
 * - "type" is a string ("layer", "page", "selection" or "all") specifying if we want to retrieve, respectively,
 * elements from the current layer, page, selection, or from all the document.
 * - "elType" is the kind of elements we want to extract (ELEMENT_TEXT, ELEMENT_IMAGE, ELEMENT_STROKE...), or nothing
 * for elements of every kind
 * Shapes (ELEMENT_SHAPE) are not exposed to Lua (out of scope for phase 1): the helper filters by type, so they are
 * simply never returned, and no API function switches on the element type.
 * It returns a tuple containing:
 * - an (optional) string to check if an error occurred
 * - a list of tuples containing for each element the element itself, and optionally (when type == all) its page and
 * optionally (when type == all or type == page) its layer number, indexed from 1 for interoperability with the lua API.
 *
 * The caller must hold a shared lock on the document while using the returned elements.
 */
static std::tuple<std::optional<std::string>,       // Error
                  std::vector<std::tuple<           // For each element
                          const Element*,           // return the element
                          std::optional<size_t>,    // its page when type == all
                          std::optional<size_t>>>>  // its layer when type == all
        getElementsFromHelper(Control* control, const std::string& type, std::optional<ElementType> elType) {
    std::vector<std::tuple<const Element*, std::optional<size_t>, std::optional<size_t>>> elements = {};

    const auto collectLayerElements = [&](const Layer* layer, std::optional<size_t> pageNumber,
                                          std::optional<size_t> layerNumber) {
        for (const Element* e: layer->getElementsView()) {
            if (!elType || e->getType() == *elType) {
                elements.push_back(std::make_tuple(e, pageNumber, layerNumber));
            }
        }
    };

    if (type == "all") {
        auto* doc = control->getDocument();
        for (size_t i = 0; i < doc->getPageCount(); i++) {
            PageRef p = doc->getPage(i);
            size_t layerID = 1;  // Layer 0 is for background and is not listed here
            for (const Layer* l: p->getLayersView()) {
                // Non-background layers and pages start at index 1
                collectLayerElements(l, std::make_optional(i + 1), std::make_optional(layerID));
                layerID++;
            }
        }
    } else if (type == "page") {
        PageRef p = control->getCurrentPage();
        size_t layerID = 1;  // Layer 0 is for background and is not listed here
        for (const Layer* l: p->getLayersView()) {
            // We index pages from 1 since this is what the Lua API assumes,
            // and non-background layers also start at index 1
            collectLayerElements(l, std::nullopt, std::make_optional(layerID));
            layerID++;
        }
    } else if (type == "layer") {
        PageRef p = control->getCurrentPage();
        Layer* layer = p->getSelectedLayer();
        collectLayerElements(layer, std::nullopt, std::nullopt);
    } else if (type == "selection") {
        auto sel = control->getWindow()->getXournal()->getSelection();
        if (sel) {
            auto v = sel->getElementsView();
            for (auto e = v.begin(); e != v.end(); ++e) {
                if (!elType || (*e)->getType() == *elType) {
                    elements.push_back(std::make_tuple(*e, std::nullopt, std::nullopt));
                }
            }
        } else {
            return std::make_tuple(std::make_optional("There is no selection"), elements);
        }
    } else {
        std::stringstream err_msg;
        err_msg << "Unknown argument (" << type << ") for getting selection";
        return std::make_tuple(std::make_optional(err_msg.str()), elements);
    }
    return std::make_tuple(std::nullopt, elements);
}

/**
 * The functions which add elements (addStrokes, addSplines, addTexts, addLinks, addImages) first read the whole table
 * into elements and add them only if all of it was read: an error leaves the document as it was.
 */
struct NewElement {
    std::unique_ptr<Element> element;
    std::string error;    ///< Returned to the script instead of an element which could not be made (addImages)
    std::string failure;  ///< Returned to the script if the element cannot be added (addImages)
};

struct ElementBatch {
    Control* control;
    /// Reads the table on top of the stack and appends what it describes. May raise a Lua error.
    void (*read)(lua_State*, ElementBatch&);
    std::vector<NewElement> elements;
};

/// What the option allowUndoRedoAction asks for
enum class UndoGrouping { GROUPED, INDIVIDUAL, NONE };

static UndoGrouping readUndoGrouping(lua_State* L) {
    lua_getfield(L, 1, "allowUndoRedoAction");
    const char* option = luaL_optstring(L, -1, "grouped");
    UndoGrouping grouping = UndoGrouping::GROUPED;
    if (strcmp("individual", option) == 0) {
        grouping = UndoGrouping::INDIVIDUAL;
    } else if (strcmp("none", option) == 0) {
        grouping = UndoGrouping::NONE;
    } else if (strcmp("grouped", option) != 0) {
        luaL_error(L, "Unrecognized undo/redo option: %s", option);
    }
    lua_pop(L, 1);
    return grouping;
}

/// Run by lua_pcall(), so that a Lua error does not skip the destructors of the caller
static int readElements(lua_State* L) {
    auto* batch = static_cast<ElementBatch*>(lua_touserdata(L, 1));
    // 2 = the array of tables
    const size_t count = lua_rawlen(L, 2);
    for (size_t a = 1; a <= count; a++) {
        lua_geti(L, 2, as_signed(a));
        if (!lua_istable(L, -1)) {
            return luaL_error(L, "Entry %d is not a table", static_cast<int>(a));
        }
        const size_t before = batch->elements.size();
        batch->read(L, *batch);
        // Each kind knows which of its numbers it can live with: a finite one can still be too large
        if (batch->elements.size() > before) {
            const auto& element = batch->elements.back().element;
            if (element && !element->hasPlace()) {
                return luaL_error(L, "Entry %d has a number which is too large", static_cast<int>(a));
            }
        }
        lua_settop(L, 2);
    }
    return 0;
}

/**
 * Adds the elements to the current layer, with the undo actions asked for, and pushes the table of results: for each
 * element its reference, or the error message.
 */
static void commitElements(lua_State* L, ElementBatch& batch, UndoGrouping grouping) {
    Control* control = batch.control;
    const PageRef page = control->getCurrentPage();  // none in a document without pages
    Layer* layer = page ? page->getSelectedLayer() : nullptr;
    size_t added = 0;
    EditRecorder edit(*control->getDocument());
    std::vector<UndoActionPtr> steps;

    lua_newtable(L);
    lua_Integer index = 0;
    for (auto& entry: batch.elements) {
        std::string error = std::move(entry.error);
        if (entry.element) {
            const Element* ptr = entry.element.get();
            std::string text = xoj::undo::insertText(*ptr);
            bool success = true;
            if (ptr->getType() == ELEMENT_IMAGE) {
                std::unique_ptr<Image> image(static_cast<Image*>(entry.element.release()));
                success = ImageHandler::addImageToDocument(std::move(image), page, control, edit);
            } else if (!layer) {
                success = false;
                entry.failure = "Error: there is no page to add the element to.";
            } else {
                edit.insert(page, *layer, std::move(entry.element));
            }
            if (success) {
                ++added;
                if (grouping == UndoGrouping::INDIVIDUAL) {
                    steps.push_back(edit.finish(std::move(text)));
                }
                lua_pushlightuserdata(L, const_cast<void*>(static_cast<const void*>(ptr)));
            } else {
                error = std::move(entry.failure);
                lua_pushstring(L, error.c_str());
            }
        } else {
            lua_pushstring(L, error.c_str());
        }
        lua_rawseti(L, -2, ++index);
    }

    if (added == 0) {
        g_warning("No elements, therefore not adding an undo action");
        return;
    }
    // With "none" no undo step tells of it
    control->getEvents().noteEdited(page);
    if (grouping == UndoGrouping::GROUPED) {
        steps.push_back(edit.finish(_("Insert elements")));
    } else if (grouping == UndoGrouping::NONE) {
        g_warning("Not allowing undo/redo action.");
    }
    for (auto& step: steps) {
        control->getUndoRedoHandler()->addUndoAction(std::move(step));
    }
}

/// The common part of the functions which add elements: `key` names the array in the argument table
static int addElements(lua_State* L, Control* control, const char* key, const char* missing,
                       void (*read)(lua_State*, ElementBatch&)) {
    // Discard any extra arguments passed in
    lua_settop(L, 1);
    luaL_checktype(L, 1, LUA_TTABLE);
    const UndoGrouping grouping = readUndoGrouping(L);

    lua_getfield(L, 1, key);
    if (!lua_istable(L, -1)) {
        return luaL_error(L, "%s", missing);
    }
    // stack now has following:
    //  1 = table arg
    //  2 = array of tables

    bool read_ok = false;
    pushGuarded(L, readElements);
    {
        ElementBatch batch{control, read, {}};
        lua_pushlightuserdata(L, &batch);
        lua_pushvalue(L, 2);
        read_ok = lua_pcall(L, 2, 0, 0) == LUA_OK;
        if (read_ok) {
            commitElements(L, batch, grouping);
        }
    }
    if (!read_ok) {
        return lua_error(L);  // the message is on top of the stack
    }
    return 1;
}

/**
 * Sets the pen settings given in the table on top of the stack, or else those of the tool, on a stroke.
 */
static void applyStrokeSettings(lua_State* L, Control* ctrl, Stroke* stroke) {
    std::string size;
    double thickness;
    int fillOpacity;
    bool filled;
    Color color;
    std::string lineStyle;
    ToolHandler* toolHandler;
    const char* tool;
    std::string allowUndoRedoAction;

    // Get attributes.
    lua_getfield(L, -1, "tool");
    lua_getfield(L, -2, "width");
    lua_getfield(L, -3, "color");
    lua_getfield(L, -4, "fill");
    lua_getfield(L, -5, "lineStyle");
    // stack now has following:
    //   -6 = table
    //   -5 = tool
    //   -4 = width
    //   -3 = color
    //   -2 = fill
    //   -1 = lineStyle

    tool = luaL_optstring(L, -5, "");  // We're gonna need the tool type.

    toolHandler = ctrl->getToolHandler();

    // TODO: (willnilges) Handle DrawingType?
    // TODO: (willnilges) Break out Eraser functionality into a new API call.

    // Set tool type
    if (strcmp("highlighter", tool) == 0) {
        stroke->setToolType(StrokeTool::HIGHLIGHTER);

        size = toolSizeToString(toolHandler->getHighlighterSize());
        thickness = toolHandler->getToolThickness(TOOL_HIGHLIGHTER)[toolSizeFromString(size)];

        fillOpacity = toolHandler->getHighlighterFill();
        filled = toolHandler->getHighlighterFillEnabled();

        Tool& tool = toolHandler->getTool(TOOL_HIGHLIGHTER);
        color = tool.getColor();
    } else {
        if (!(strcmp("pen", tool) == 0)) {
            const std::string msg = FS(_F("Unknown stroke type: \"{1}\", defaulting to pen") % tool);
            g_warning("%s", msg.c_str());
        }
        stroke->setToolType(StrokeTool::PEN);

        size = toolSizeToString(toolHandler->getPenSize());
        thickness = toolHandler->getToolThickness(TOOL_PEN)[toolSizeFromString(size)];

        fillOpacity = toolHandler->getPenFill();
        filled = toolHandler->getPenFillEnabled();

        Tool& tool = toolHandler->getTool(TOOL_PEN);
        color = tool.getColor();
        lineStyle = StrokeStyle::formatStyle(tool.getLineStyle());
    }

    // Set width
    if (lua_isnumber(L, -4)) {  // Check if the width was provided
        const double width = checkFinite(L, -4, "'width'");
        if (width < 0) {
            luaL_error(L, "'width' must not be negative");
        }
        stroke->setWidth(width);
    } else {
        stroke->setWidth(thickness);
    }

    // Set color
    if (lua_isinteger(L, -3)) {  // Check if the color was provided
        if (lua_tointeger(L, -3) < 0 || lua_tointeger(L, -3) > 0xffffffff) {
            luaL_error(L, "'color' must be a color as 0xRRGGBB");
        }
        stroke->setColor(static_cast<Color>(static_cast<uint32_t>(as_unsigned(lua_tointeger(L, -3)))));
    } else {
        stroke->setColor(color);
    }

    // Set fill
    if (lua_isinteger(L, -2)) {  // Check if fill settings were provided
        if (lua_tointeger(L, -2) < -1 || lua_tointeger(L, -2) > 255) {
            luaL_error(L, "'fill' must be an opacity from 0 to 255, or -1 for no fill");
        }
        stroke->setFill(static_cast<int>(lua_tointeger(L, -2)));
    } else if (filled) {
        stroke->setFill(fillOpacity);
    } else {
        stroke->setFill(-1);  // No fill
    }

    // Set line style
    if (lua_isstring(L, -1)) {  // Check if line style settings were provided
        stroke->setLineStyle(StrokeStyle::parseStyle(lua_tostring(L, -1)));
    } else {
        stroke->setLineStyle(StrokeStyle::parseStyle(lineStyle.data()));
    }

    // stack cleanup is needed as this is a helper function
    lua_pop(L, 5);  // Finally done with all that Lua data.
}

static void readSpline(lua_State* L, ElementBatch& batch) {
    lua_getfield(L, -1, "coordinates");  // get coordinates of the current spline
    if (!lua_istable(L, -1)) {
        luaL_error(L, "Missing coordinate table!");
    }
    const size_t numCoords = lua_rawlen(L, -1);
    // Check if the list is divisible by 8.
    if (numCoords % 8 != 0) {
        luaL_error(L, "Point table incomplete!");
    }

    // Owned by the batch from the start: a Lua error skips the destructors of this function
    batch.elements.push_back({std::make_unique<Stroke>(), {}, {}});
    auto* stroke = static_cast<Stroke*>(batch.elements.back().element.get());
    // Now take that gigantic list of splines and create SplineSegments out of them.
    for (size_t i = 0; i < numCoords; i += 8) {
        double coords[8];
        for (size_t k = 0; k < 8; k++) {
            lua_geti(L, -1, as_signed(i + k + 1));
            coords[k] = checkFinite(L, -1, "Each coordinate");
            lua_pop(L, 1);
        }
        // start, ctrl1, ctrl2, end
        Point start = Point(coords[0], coords[1], Point::NO_PRESSURE);
        Point ctrl1 = Point(coords[2], coords[3], Point::NO_PRESSURE);
        Point ctrl2 = Point(coords[4], coords[5], Point::NO_PRESSURE);
        Point end = Point(coords[6], coords[7], Point::NO_PRESSURE);
        SplineSegment segment = SplineSegment(start, ctrl1, ctrl2, end);
        for (Point point: segment.toPointSequence()) {
            stroke->addPoint(point);
        }
        // TODO: (willnilges) Is there a way we can get Pressure with Splines?
    }
    lua_pop(L, 1);  // cleanup coordinates table

    if (stroke->getPointCount() < 2) {
        g_warning("Stroke shorter than two points. Discarding. (Has %zu)", stroke->getPointCount());
        batch.elements.pop_back();
        return;
    }
    applyStrokeSettings(L, batch.control, stroke);
}

/**
 * Given a table containing a series of splines, draws a batch of strokes on the canvas.
 * Expects a table of tables containing eight coordinate pairs, along with attributes of the stroke.
 *
 * @param opts {splines:{coordinates:number[], tool:string, width:number, color:integer, fill:number,
 * linestyle:string}[], allowUndoRedoAction:string}
 * @return lightuserdata[] references to the created strokes
 *
 * Required Arguments: splines
 * Optional Arguments: pressure, tool, width, color, fill, lineStyle
 *
 * If optional arguments are not provided, the specified tool settings are used.
 * If the tool is not provided, the current pen settings are used.
 * The only tools supported are Pen and Highlighter.
 *
 * The function expects 8 points per spline segment. Due to the nature of cubic
 * splines, you must pass your points in a repeating pattern:
 * startX, startY, ctrl1X, ctrl1Y, ctrl2X, ctrl2Y, endX, endY, startX, startY, ...
 *
 * The function checks that the length of the coordinate table is divisible by eight, and will throw
 * an error if it is not.
 *
 * Example: local refs = app.addSplines({
 *            ["splines"] = { -- The outer table is a table of strokes
 *                ["coordinates"] = { -- Each inner table is a coord stream that represents SplineSegments that can be
 * assembled into a stroke
 *                  [1] = 880.0, // Every eight coordinates (4 pairs) is a SplineSegment
 *                  [2] = 874.0,
 *                  [3] = 881.3295,
 *                  [4] = 851.5736,
 *                  [5] = 877.2915,
 *                  [6] = 828.2946,
 *                  [7] = 875.1697,
 *                  [8] = 806.0,
 *                  ... -- A spline can be made up of as many SplineSegments as is necessary.
 *                },
 *                -- Tool options are also specified per-stroke
 *                ["width"] = 1.4,
 *                ["color"] = 0xff0000,
 *                ["fill"] = 0,
 *                ["tool"] = "pen",
 *                ["lineStyle"] = "plain"
 *            },
 *            ["allowUndoRedoAction"] = "grouped", -- Each batch of splines can be grouped into one undo/redo action (or
 * "individual" or "none")
 *        })
 */
static int applib_addSplines(lua_State* L) {
    return addElements(L, controlWithWindow(L), "splines", "Missing spline table!", readSpline);
}

static void readStroke(lua_State* L, ElementBatch& batch) {
    lua_getfield(L, -1, "x");  // get x array of current stroke
    if (!lua_istable(L, -1)) {
        luaL_error(L, "Missing X-Coordinate table!");
    }
    lua_getfield(L, -2, "y");  // get y array of current stroke
    if (!lua_istable(L, -1)) {
        luaL_error(L, "Missing Y-Coordinate table!");
    }
    lua_getfield(L, -3, "pressure");

    // stack now has following:
    //   -4 = current stroke, -3 = x, -2 = y, -1 = pressure

    // Make sure all arrays are the same length.
    const size_t points = lua_rawlen(L, -3);
    if (points != lua_rawlen(L, -2)) {
        luaL_error(L, "X and Y vectors are not equal length!");
    }
    const size_t pressurePoints = lua_istable(L, -1) ? lua_rawlen(L, -1) : 0;
    if (points != pressurePoints && pressurePoints > 0) {
        luaL_error(L, "Pressure vector is not equal length!");
    }

    // Check and make sure there's enough points (need at least 2)
    if (points < 2) {
        g_warning("Stroke shorter than two points. Discarding. (Has %zu/2)", points);
        lua_pop(L, 3);
        return;
    }

    batch.elements.push_back({std::make_unique<Stroke>(), {}, {}});  // as in readSpline()
    auto* stroke = static_cast<Stroke*>(batch.elements.back().element.get());
    // Add points to the stroke. Include pressure, if it exists.
    for (size_t i = 1; i <= points; i++) {
        lua_geti(L, -3, as_signed(i));
        lua_geti(L, -3, as_signed(i));
        Point point(checkFinite(L, -2, "Each X-Coordinate"), checkFinite(L, -1, "Each Y-Coordinate"),
                    Point::NO_PRESSURE);
        lua_pop(L, 2);
        if (pressurePoints > 0) {
            lua_geti(L, -1, as_signed(i));
            point.z = checkFinite(L, -1, "Each pressure value");
            if (point.z < 0 && point.z != Point::NO_PRESSURE) {
                luaL_error(L, "Each pressure value must be positive, or -1 for none");
            }
            lua_pop(L, 1);
        }
        stroke->addPoint(point);
    }
    lua_pop(L, 3);  // cleanup the arrays

    applyStrokeSettings(L, batch.control, stroke);
}

/**
 * Given a table of sets of points, draws a batch of strokes on the canvas.
 * Expects three tables of equal length: one for X, one for Y, and one for
 * stroke pressure, along with attributes of the stroke. Each stroke has
 * attributes handled individually.
 *
 * @param opts {strokes:{X:number[], Y:number[], pressure:number[], tool:string, width:number, color:integer,
 * fill:number, linestyle:string}[], allowUndoRedoAction:string}
 * @return lightuserdata[] references to the created strokes
 *
 * Required Arguments: X, Y
 * Optional Arguments: pressure, tool, width, color, fill, lineStyle
 *
 * If optional arguments are not provided, the specified tool settings are used.
 * If the tool is not provided, the current pen settings are used.
 * The only tools supported are Pen and Highlighter.
 *
 * The function checks for consistency among table lengths, and throws an
 * error if there is a discrepancy
 *
 * Example:
 *
 * local refs = app.addStrokes({
 *     ["strokes"] = { -- The outer table is a table of strokes
 *         {   -- Inside a stroke are three tables of equivalent length that represent a series of points
 *             ["x"]        = { [1] = 110.0, [2] = 120.0, [3] = 130.0, ... },
 *             ["y"]        = { [1] = 200.0, [2] = 205.0, [3] = 210.0, ... },
 *             ["pressure"] = { [1] = 0.8,   [2] = 0.9,   [3] = 1.1, ... },
 *             -- Each stroke has individually handled options
 *             ["tool"] = "pen",
 *             ["width"] = 3.8,
 *             ["color"] = 0xa000f0,
 *             ["fill"] = 0,
 *             ["lineStyle"] = "solid",
 *         },
 *         {
 *             ["x"]        = { [1] = 310.0, [2] = 320.0, [3] = 330.0, ... },
 *             ["y"]        = { [1] = 300.0, [2] = 305.0, [3] = 310.0, ... },
 *             ["pressure"] = { [1] = 3.0,   [2] = 3.0,   [3] = 3.0, ... },
 *             ["tool"] = "pen",
 *             ["width"] = 1.21,
 *             ["color"] = 0x808000,
 *             ["fill"] = 0,
 *             ["lineStyle"] = "solid",
 *         },
 *         {
 *             ["x"]        = { [1] = 27.0,  [2] = 28.0,  [3] = 30.0, ... },
 *             ["y"]        = { [1] = 100.0, [2] = 102.3, [3] = 102.5, ... },
 *             ["pressure"] = { [1] = 1.0,   [2] = 1.0,   [3] = 1.0, ... },
 *             ["tool"] = "pen",
 *             ["width"] = 1.0,
 *             ["color"] = 0x00aaaa,
 *             ["fill"] = 0,
 *             ["lineStyle"] = "dashdot",
 *         },
 *     },
 *     ["allowUndoRedoAction"] = "grouped", -- Each batch of strokes can be grouped into one undo/redo action (or
 * "individual" or "none")
 * })
 */
static int applib_addStrokes(lua_State* L) {
    return addElements(L, controlWithWindow(L), "strokes", "Missing stroke table!", readStroke);
}

XojFont xoj::plugin::api::textFontAt(lua_State* L, int index, const XojFont& without) {
    index = lua_absindex(L, index);
    if (lua_isnil(L, index)) {
        return without;
    }
    if (!lua_istable(L, index)) {
        luaL_error(L, "'font' value must be a table!");
    }
    lua_getfield(L, index, "name");
    lua_getfield(L, index, "size");
    // Both are read before anything is made which a Lua error would not free
    const double size = lua_isnil(L, -1) ? without.getSize() : checkPositive(L, -1, "The font size");
    const char* name = luaL_optstring(L, -2, without.getName().c_str());
    XojFont font{};
    font.setName(name);
    font.setSize(size);
    lua_pop(L, 2);
    return font;
}

static void readText(lua_State* L, ElementBatch& batch) {
    batch.elements.push_back({std::make_unique<Text>(), {}, {}});
    auto* text = static_cast<Text*>(batch.elements.back().element.get());

    // get default color
    const Color default_color = batch.control->getToolHandler()->getTool(TOOL_TEXT).getColor();
    // default font
    XojFont& default_font = batch.control->getSettings()->getFont();

    lua_getfield(L, -1, "text");

    lua_getfield(L, -2, "font");  // {name="", size=0}
    lua_getfield(L, -3, "color");
    lua_getfield(L, -4, "x");
    lua_getfield(L, -5, "y");
    lua_getfield(L, -6, "wrap");

    // stack now has following:
    //    1 = global params table
    //   -8 = texts array
    //   -7 = current text-params table
    //   -6 = text
    //   -5 = font-table
    //   -4 = color
    //   -3 = x
    //   -2 = y
    //   -1 = wrap

    if (!lua_isstring(L, -6)) {
        luaL_error(L, "Missing text!/'text' must be a string");
    }
    text->setText(lua_tostring(L, -6));
    text->setFont(xoj::plugin::api::textFontAt(L, -5, default_font));

    if (lua_isinteger(L, -4)) {  // Check if the color was provided
        uint32_t color = static_cast<uint32_t>(as_unsigned(lua_tointeger(L, -4)));
        if (color > 0xffffff) {
            std::stringstream msg;
            msg << "Color 0x" << std::hex << color << " is no valid RGB color.";
            luaL_error(L, "%s", msg.str().c_str());  // Lua's formats have no %x for hex numbers
        }
        text->setColor(Color(color | 0xff000000U));
    } else if (lua_isnil(L, -4)) {
        text->setColor(default_color);
    } else {
        luaL_error(L, "'color' must be an integer/hex-code or unset");
    }

    if (!lua_isnumber(L, -3)) {  // Check if x was provided
        luaL_error(L, "Missing X-Coordinate!/must be a number");
    }
    if (!lua_isnumber(L, -2)) {  // Check if y was provided
        luaL_error(L, "Missing Y-Coordinate!/must be a number");
    }
    text->move(checkFinite(L, -3, "The X-Coordinate"), checkFinite(L, -2, "The Y-Coordinate"));

    double wrap = Text::NO_WRAP;
    if (!lua_isnil(L, -1)) {
        wrap = checkFinite(L, -1, "'wrap'");
        if (wrap <= 0 && wrap != Text::NO_WRAP) {
            luaL_error(L, "'wrap' must be positive");
        }
    }
    text->setWrap(wrap);
}

/**
 * Adds textboxes as specified to the current layer.
 *
 * Global parameters:
 *   - texts table: array of text-parameter-tables
 *   - allowUndoRedoAction string: Decides how the change gets introduced into the undoRedo action list "individual",
 * "grouped" or "none"
 *
 * @param opts {texts:{text:string, font:{name:string, size:number}, color:integer, x:number, y:number,
 * wrap:number|nil}[], allowUndoRedoAction:string}
 * @return lightuserdata[] references to the created text elements
 *
 * Parameters per textbox:
 *   - text string: content of the textbox (required)
 *   - font table {name string, size number} (default: currently configured font/size from the settings)
 *   - color integer: RGB hex code for the text-color (default: color of text tool)
 *   - x number: x-position of the box (upper left corner) (required)
 *   - y number: y-position of the box (upper left corner) (required)
 *   - wrap number|nil: width of the wrap (default: no wrap)
 *
 * Example:
 *
 * local refs = app.addTexts{texts={
 *   {
 *     text="Hello World",
 *     font={name="Noto Sans Mono Medium", size=8.0},
 *     color=0x1259b9,
 *     x = 50.0,
 *     y = 50.0,
 *   },
 *   {
 *     text="Testing some long text that may need wrapping",
 *     font={name="Noto Sans Mono Medium", size=8.0},
 *     color=0x0,
 *     x = 150.0,
 *     y = 50.0,
 *     wrap = 200.0,
 *   },
 * }
 */
static int applib_addTexts(lua_State* L) {
    return addElements(L, controlWithWindow(L), "texts", "Missing text table!", readText);
}

/**
 * Returns a list of lua table of the texts (from current selection / current layer / current page / all pages).
 * When called with "page" to retrieve all elements on the current page, it also adds a field "layer" for the
 * layer containing the element, and when called with "all" it additionally adds a field "page" containing its page
 * index together with its layer (all of them being indexed from 1).
 *
 * Is mostly inverse to app.addTexts (except getTexts may also retrieve the width/height/page/layer of the textbox)
 *
 * @param type string "selection" or "layer" or "page" or "all"
 * @return {text:string, font:{name:string, size:number}, color:integer, x:number, y:number, wrap:number|nil,
 * width:number, height:number, ref:lightuserdata, page:number|nil, layer:number|nil}[] texts
 *
 * Required argument: type ("selection" or "layer" or "page" or "all")
 *
 * Example: local texts = app.getTexts("all")
 *
 * possible return value:
 * {
 *   {
 *     text = "Hello World",
 *     font = {
 *             name = "Noto Sans Mono Medium",
 *             size = 8.0,
 *            },
 *     color = 0x1259b9,
 *     x = 127.0,
 *     y = 70.0,
 *     width = 55.0,
 *     height = 23.0,
 *     ref = userdata: 0x5f644c0700d0
 *     page = 1, -- Only present when called with the "all" argument
 *     layer = 1, -- Only present when called with the "all" or "page" argument
 *   },
 *   {
 *     text = "Testing some long text that may need wrapping",
 *     font = {
 *             name = "Noto Sans Mono Medium",
 *             size = 8.0,
 *            },
 *     color = 0x0,
 *     x = 150.0,
 *     y = 70.0,
 *     wrap = 200.0,
 *     width = 55.0,
 *     height = 23.0,
 *     ref = userdata: 0x5f644c0701e8
 *     page = 2,
 *     layer = 1,
 *   },
 * }
 *
 */
static int applib_getTexts(lua_State* L) {
    std::string type = luaL_checkstring(L, 1);
    Control* control = controlWithWindow(L);

    // Discard any extra arguments passed in
    lua_settop(L, 1);
    luaL_checktype(L, 1, LUA_TSTRING);

    auto lock = std::shared_lock(*control->getDocument());
    const auto& [err, elements] = getElementsFromHelper(control, type, ELEMENT_TEXT);
    if (err.has_value()) {
        return luaLErrorAfterUnlock(L, lock, err.value());
    }

    lua_newtable(L);  // create table of the elements
    int currTextNo = 0;

    // stack now has following:
    //  1 = type (string)
    // -1 = table of texts (to be returned)

    for (const auto [e, page_nb, layer]: elements) {
        auto* t = static_cast<const Text*>(e);
        lua_pushinteger(L, ++currTextNo);  // index for later (settable)
        lua_newtable(L);                   // create text table

        // stack now has following:
        //  1 = type (string)
        // -3 = table of texts (to be returned)
        // -2 = index of the current text
        // -1 = current text table

        lua_pushstring(L, t->getText().c_str());
        lua_setfield(L, -2, "text");  // add text to text element

        lua_newtable(L);  // font table to stack
        lua_pushstring(L, t->getFontName().c_str());
        lua_setfield(L, -2, "name");  // add font to text
        lua_pushnumber(L, t->getFontSize());
        lua_setfield(L, -2, "size");  // add size to text
        lua_setfield(L, -2, "font");  // insert font-table to text element

        lua_pushinteger(L, as_signed(uint32_t(t->getColor()) & 0xffffffU));
        lua_setfield(L, -2, "color");  // add color to text

        auto [x, y] = t->getOrigin();
        lua_pushnumber(L, x);
        lua_setfield(L, -2, "x");  // add x coordindate to text

        lua_pushnumber(L, y);
        lua_setfield(L, -2, "y");  // add y coordinate to text

        auto wrap = t->getWrap();
        if (wrap != Text::NO_WRAP) {
            lua_pushnumber(L, t->getWrap());
            lua_setfield(L, -2, "wrap");  // add wrap to text
        }

        const auto& box = t->getBoundingBox();
        lua_pushnumber(L, box.width);
        lua_setfield(L, -2, "width");  // add width to text

        lua_pushnumber(L, box.height);
        lua_setfield(L, -2, "height");  // add height to text

        lua_pushlightuserdata(L, const_cast<void*>(static_cast<const void*>(t)));
        lua_setfield(L, -2, "ref");

        if (layer.has_value()) {
            lua_pushinteger(L, as_signed(layer.value()));
            lua_setfield(L, -2, "layer");  // add layer to text
        }

        if (page_nb.has_value()) {
            lua_pushinteger(L, as_signed(page_nb.value()));
            lua_setfield(L, -2, "page");  // add page to text
        }

        lua_settable(L, -3);  // add text to elements
    }
    return 1;
}

static void readLink(lua_State* L, ElementBatch& batch) {
    batch.elements.push_back({std::make_unique<Link>(), {}, {}});
    auto* link = static_cast<Link*>(batch.elements.back().element.get());

    // get default color
    const Color default_color = batch.control->getToolHandler()->getTool(TOOL_LINK).getColor();
    // default font
    XojFont& default_font = batch.control->getSettings()->getFont();

    lua_getfield(L, -1, "text");
    lua_getfield(L, -2, "url");
    lua_getfield(L, -3, "alignment");

    // handle font table
    lua_getfield(L, -4, "font");  // {name="", size=0}
    if (lua_istable(L, -1)) {
        lua_getfield(L, -1, "name");
        lua_getfield(L, -2, "size");
    } else if (lua_isnil(L, -1)) {
        // push two dummy values if font is unset/no table
        lua_pushnil(L);
        lua_pushnil(L);
    } else {
        luaL_error(L, "'font' value must be a table!");
    }

    lua_getfield(L, -7, "color");
    lua_getfield(L, -8, "x");
    lua_getfield(L, -9, "y");

    // stack now has following:
    //    1 = global params table
    //   -11 = links array
    //   -10 = current link-params table
    //   -9 = text
    //   -8 = url
    //   -7 = alignment
    //   -6 = font-table
    //   -5 = fontname
    //   -4 = fontsize
    //   -3 = color
    //   -2 = x
    //   -1 = y

    if (!lua_isstring(L, -9)) {
        luaL_error(L, "Missing text!/'text' must be a string");
    }
    link->setText(lua_tostring(L, -9));

    if (!lua_isstring(L, -8)) {
        luaL_error(L, "Missing url!/'url' must be a string");
    }
    {
        const std::string address = lua_tostring(L, -8);
        std::shared_lock lock(*batch.control->getDocument());
        link->setLink(linkFromAddress(address, *batch.control->getDocument()));
    }

    const lua_Integer alignment = luaL_optinteger(L, -7, TextAlignment::LEFT);
    if (alignment < TextAlignment::LEFT || alignment > TextAlignment::RIGHT) {
        luaL_error(L, "'alignment' must be one of app.C.Alignment_*");
    }
    link->setAlignment(static_cast<TextAlignment::Value>(alignment));

    const double size = lua_isnil(L, -4) ? default_font.getSize() : checkPositive(L, -4, "The font size");
    XojFont font{};
    font.setName(luaL_optstring(L, -5, default_font.getName().c_str()));
    font.setSize(size);
    link->setFont(font);

    if (lua_isinteger(L, -3)) {  // Check if the color was provided
        uint32_t color = static_cast<uint32_t>(as_unsigned(lua_tointeger(L, -3)));
        if (color > 0xffffff) {
            std::stringstream msg;
            msg << "Color 0x" << std::hex << color << " is no valid RGB color.";
            luaL_error(L, "%s", msg.str().c_str());  // Lua's formats have no %x for hex numbers
        }
        link->setColor(Color(color | 0xff000000U));
    } else if (lua_isnil(L, -3)) {
        link->setColor(default_color);
    } else {
        luaL_error(L, "'color' must be an integer/hex-code or unset");
    }

    if (!lua_isnumber(L, -2)) {  // Check if x was provided
        luaL_error(L, "Missing X-Coordinate!/must be a number");
    }
    if (!lua_isnumber(L, -1)) {  // Check if y was provided
        luaL_error(L, "Missing Y-Coordinate!/must be a number");
    }
    link->setTransformation(xoj::util::Matrix::TRANSLATION(checkFinite(L, -2, "The X-Coordinate"),
                                                           checkFinite(L, -1, "The Y-Coordinate")));
}

/**
 * Adds url links as specified to the current layer.
 *
 * Global parameters:
 *   - links table: array of link-parameter-tables
 *   - allowUndoRedoAction string: Decides how the change gets introduced into the undoRedo action list "individual",
 * "grouped" or "none"
 *
 * @param opts {links:{text:string, url:string, alignment:integer|nil, font:{name:string, size:number}, color:integer,
 * x:number, y:number}[], allowUndoRedoAction:string}
 * @return lightuserdata[] references to the created link elements
 *
 * Parameters per link:
 *   - text string: displayed text (required)
 *   - url string: url this link refers to (required)
 *   - alignment integer: text alignment, use app.C.Alignment_* (default: app.C.Alignment_left = 0)
 *   - font table {name string, size number} (default: currently configured font/size from the settings)
 *   - color integer: RGB hex code for the text-color (default: color of text tool)
 *   - x number: x-position of the box (upper left corner) (required)
 *   - y number: y-position of the box (upper left corner) (required)
 *
 * Example:
 *
 * local refs = app.addLinks{links={
 *   {
 *     text="Xournal++ Website",
 *     url="https://xournalpp.github.io",
 *     alignment=app.C.Alignment_left,
 *     font={name="Noto Sans Mono Medium", size=8.0},
 *     color=0x1259b9,
 *     x = 50.0,
 *     y = 50.0,
 *   },
 *   {
 *     text="email address",
 *     url="mailto:admin@example.com",
 *     alignment=app.C.Alignment_center,
 *     font={name="Noto Sans Mono Medium", size=8.0},
 *     color=0x0,
 *     x = 150.0,
 *     y = 50.0,
 *   },
 * }
 */
static int applib_addLinks(lua_State* L) {
    return addElements(L, controlWithWindow(L), "links", "Missing link table!", readLink);
}

/**
 * Returns a list of lua table of the url links (from current selection / current layer / current page / all pages).
 * When called with "page" to retrieve all elements on the current page, it also adds a field "layer" for the
 * layer containing the element, and when called with "all" it additionally adds a field "page" containing its page
 * index together with its layer (all of them being indexed from 1).
 *
 * Is mostly inverse to app.addLinks (except getLinks may also retrieve the width/height/page/layer of the link box)
 *
 * @param type string "selection" or "layer" or "page" or "all"
 * @return {text:string, url:string, alignment:integer, font:{name:string, size:number}, color:integer, x:number,
 * y:number, width:number, height:number, ref:lightuserdata, page:number|nil, layer:number|nil}[] links
 *
 * Required argument: type ("selection" or "layer" or "page" or "all")
 *
 * Example: local links = app.getLinks("all")
 *
 * possible return value:
 * {
 *   {
 *     text = "Xournal++ Website",
 *     url  = "https://xournalpp.github.io",
 *     alignment = 0,  -- app.C.Alignment_left
 *     font = {
 *             name = "Noto Sans Mono Medium",
 *             size = 8.0,
 *            },
 *     color = 0x1259b9,
 *     x = 50.0,
 *     y = 50.0,
 *     width = 89.0,
 *     height = 16.0,
 *     ref = userdata: 0x5f644c0700d0
 *     page = 1, -- Only present when called with the "all" argument
 *     layer = 1, -- Only present when called with the "all" or "page" argument
 *   },
 *   {
 *     text = "email address",
 *     url  = "mailto:admin@example.com",
 *     alignment = 1 -- app.C.Alignment_center
 *     font = {
 *             name = "Noto Sans Mono Medium",
 *             size = 8.0,
 *            },
 *     color = 0x0,
 *     x = 150.0,
 *     y = 50.0,
 *     width = 69.0,
 *     height = 16.0,
 *     ref = userdata: 0x5f644c0701e8
 *     page = 2,
 *     layer = 1,
 *   },
 * }
 *
 */
static int applib_getLinks(lua_State* L) {
    std::string type = luaL_checkstring(L, 1);
    Control* control = controlWithWindow(L);

    // Discard any extra arguments passed in
    lua_settop(L, 1);
    luaL_checktype(L, 1, LUA_TSTRING);

    auto lock = std::shared_lock(*control->getDocument());
    const auto& [err, elements] = getElementsFromHelper(control, type, ELEMENT_LINK);
    if (err.has_value()) {
        return luaLErrorAfterUnlock(L, lock, err.value());
    }

    lua_newtable(L);  // create table of the elements
    int currLinkNo = 0;

    // stack now has following:
    //  1 = type (string)
    // -1 = table of links (to be returned)

    for (const auto [e, page_nb, layer]: elements) {
        auto* l = static_cast<const Link*>(e);
        lua_pushinteger(L, ++currLinkNo);  // index for later (settable)
        lua_newtable(L);                   // create link table

        // stack now has following:
        //  1 = type (string)
        // -3 = table of links (to be returned)
        // -2 = index of the current link
        // -1 = current link table

        lua_pushstring(L, l->getText().c_str());
        lua_setfield(L, -2, "text");  // add text to link element

        lua_pushstring(L, toLinkAddress(l->getLink(), *control->getDocument()).c_str());
        lua_setfield(L, -2, "url");  // add url to link element

        lua_pushinteger(L, l->getAlignment());
        lua_setfield(L, -2, "alignment");  // add alignment to link element

        lua_newtable(L);  // font table to stack
        auto font = l->getFont();
        lua_pushstring(L, font.getName().c_str());
        lua_setfield(L, -2, "name");  // add font to link
        lua_pushnumber(L, font.getSize());
        lua_setfield(L, -2, "size");  // add size to link
        lua_setfield(L, -2, "font");  // insert font-table to link element

        lua_pushinteger(L, as_signed(uint32_t(l->getColor()) & 0xffffffU));
        lua_setfield(L, -2, "color");  // add color to link

        auto [x, y] = l->getOrigin();
        lua_pushnumber(L, x);
        lua_setfield(L, -2, "x");  // add x coordindate to link

        lua_pushnumber(L, y);
        lua_setfield(L, -2, "y");  // add y coordinate to link

        const auto& box = l->getBoundingBox();
        lua_pushnumber(L, box.width);
        lua_setfield(L, -2, "width");  // add width to link

        lua_pushnumber(L, box.height);
        lua_setfield(L, -2, "height");  // add height to link

        lua_pushlightuserdata(L, const_cast<void*>(static_cast<const void*>(l)));
        lua_setfield(L, -2, "ref");

        if (layer.has_value()) {
            lua_pushinteger(L, as_signed(layer.value()));
            lua_setfield(L, -2, "layer");  // add layer to link
        }

        if (page_nb.has_value()) {
            lua_pushinteger(L, as_signed(page_nb.value()));
            lua_setfield(L, -2, "page");  // add page to link
        }

        lua_settable(L, -3);  // add link to elements
    }
    return 1;
}

/**
 * Counts the elements of every kind, also of those which no other function returns (formulas, shapes)
 *
 * Required argument: type ("selection" or "layer" or "page" or "all")
 *
 * Example: local n = app.getElementCount("layer")
 */
static int applib_getElementCount(lua_State* L) {
    std::string type = luaL_checkstring(L, 1);
    Control* control = controlWithWindow(L);

    auto lock = std::shared_lock(*control->getDocument());
    const auto& [err, elements] = getElementsFromHelper(control, type, std::nullopt);
    if (err.has_value()) {
        return luaLErrorAfterUnlock(L, lock, err.value());
    }
    lua_pushinteger(L, as_signed(elements.size()));
    return 1;
}

/**
 * Puts a Lua Table of the Strokes (from the selection tool / selected layer / selected page / all document) onto the
 * stack. When called with "page" to retrieve all elements on the current page, it also adds a field "layer" for
 * the layer containing the element, and when called with "all" it additionally adds a field "page" containing its page
 * index together with its layer (all of them being indexed from 1).
 *
 * Is inverse to app.addStrokes
 *
 * @param type string "selection" or "layer" or "page" or "all"
 * @return {x:number[], y:number[], pressure:number[], tool:string, width:number, color:integer, fill:number,
 * linestyle:string, ref:lightuserdata, page:number|nil, layer:number|nil}[] strokes
 *
 * Required argument: type ("selection" or "layer" or "page" or "all")
 *
 * Example: local strokes = app.getStrokes("all")
 *
 * possible return value:
 * {
 *         {   -- Inside a stroke are three tables of equivalent length that represent a series of points
 *             ["x"]        = { [1] = 110.0, [2] = 120.0, [3] = 130.0, ... },
 *             ["y"]        = { [1] = 200.0, [2] = 205.0, [3] = 210.0, ... },
 *             -- pressure is only present if pressure is set -> pressure member might be nil
 *             ["pressure"] = { [1] = 0.8,   [2] = 0.9,   [3] = 1.1, ... },
 *             -- Each stroke has individually handled options
 *             ["tool"] = "pen",
 *             ["width"] = 3.8,
 *             ["color"] = 0xa000f0,
 *             ["fill"] = 0,
 *             ["lineStyle"] = "plain",
 *             ["ref"] = userdata: 0x5f644c02c538,
 *             ["page"] = 1, -- Only present when called with "all"
 *             ["layer"] = 1, -- Only present when called with "all" or "page"
 *         },
 *         {
 *             ["x"]         = {207, 207.5, 315.2, 315.29, 207.5844},
 *             ["y"]         = {108, 167.4, 167.4, 108.70, 108.7094},
 *             ["tool"]      = "pen",
 *             ["width"]     = 0.85,
 *             ["color"]     = 16744448,
 *             ["fill"]      = -1,
 *             ["lineStyle"] = "plain",
 *             ["ref"] = userdata: 0x5f644c02d440
 *             ["page"] = 2,
 *             ["layer"] = 1,
 *         },
 *         {
 *             ["x"]         = {387.60, 387.6042, 500.879, 500.87, 387.604},
 *             ["y"]         = {153.14, 215.8661, 215.866, 153.14, 153.148},
 *             ["tool"]      = "pen",
 *             ["width"]     = 0.85,
 *             ["color"]     = 16744448,
 *             ["fill"]      = -1,
 *             ["lineStyle"] = "plain",
 *             ["ref"] = userdata: 0x5f644c0700d0
 *             ["page"] = 2,
 *             ["layer"] = 2,
 *         },
 * }
 */
static int applib_getStrokes(lua_State* L) {
    std::string type = luaL_checkstring(L, 1);
    Control* control = controlWithWindow(L);

    // Discard any extra arguments passed in
    lua_settop(L, 1);
    luaL_checktype(L, 1, LUA_TSTRING);

    auto lock = std::shared_lock(*control->getDocument());
    const auto& [err, elements] = getElementsFromHelper(control, type, ELEMENT_STROKE);
    if (err.has_value()) {
        return luaLErrorAfterUnlock(L, lock, err.value());
    }

    lua_newtable(L);  // create table of the elements
    int currStrokeNo = 0;
    int currPointNo = 0;

    // stack now has following:
    //  1 = type (string)
    // -1 = table of strokes (to be returned)

    for (const auto [e, page_nb, layer]: elements) {
        auto* s = static_cast<const Stroke*>(e);
        lua_pushinteger(L, ++currStrokeNo);  // index for later (settable)
        lua_newtable(L);                     // create stroke table

        // stack now has following:
        //  1 = type (string)
        // -3 = table of strokes (to be returned)
        // -2 = index of the current stroke
        // -1 = current stroke

        lua_newtable(L);  // create table of x-coordinates
        for (auto p: s->getPointVector()) {
            lua_pushinteger(L, ++currPointNo);  // key
            lua_pushnumber(L, p.x);             // value
            lua_settable(L, -3);                // insert
        }
        lua_setfield(L, -2, "x");  // add x-coordinates to stroke
        currPointNo = 0;

        lua_newtable(L);  // create table for y-coordinates
        for (auto p: s->getPointVector()) {
            lua_pushinteger(L, ++currPointNo);  // key
            lua_pushnumber(L, p.y);             // value
            lua_settable(L, -3);                // insert
        }
        lua_setfield(L, -2, "y");  // add y-coordinates to stroke
        currPointNo = 0;

        if (s->hasPressure()) {
            lua_newtable(L);  // create table for pressures
            for (auto p: s->getPointVector()) {
                lua_pushinteger(L, ++currPointNo);  // key
                lua_pushnumber(L, p.z);             // value
                lua_settable(L, -3);                // insert
            }
            lua_setfield(L, -2, "pressure");  // add pressures to stroke
            currPointNo = 0;
        }

        // stack now has following:
        //  1 = type (string)
        // -3 = table of strokes (to be returned)
        // -2 = index of the current stroke
        // -1 = current stroke

        StrokeTool tool = s->getToolType();
        if (tool == StrokeTool::PEN) {
            lua_pushstring(L, "pen");
        } else if (tool == StrokeTool::ERASER) {
            lua_pushstring(L, "eraser");
        } else if (tool == StrokeTool::HIGHLIGHTER) {
            lua_pushstring(L, "highlighter");
        } else {
            return luaLErrorAfterUnlock(L, lock, "Unknown StrokeTool::Value.");
        }
        lua_setfield(L, -2, "tool");  // add tool to stroke

        lua_pushnumber(L, s->getWidth());
        lua_setfield(L, -2, "width");  // add width to stroke

        lua_pushinteger(L, as_signed(uint32_t(s->getColor()) & 0xffffffU));
        lua_setfield(L, -2, "color");  // add color to stroke

        lua_pushinteger(L, s->getFill());
        lua_setfield(L, -2, "fill");  // add fill to stroke

        lua_pushstring(L, StrokeStyle::formatStyle(s->getLineStyle()).c_str());
        lua_setfield(L, -2, "lineStyle");  // add linestyle to stroke

        lua_pushlightuserdata(L, const_cast<void*>(static_cast<const void*>(s)));
        lua_setfield(L, -2, "ref");

        if (layer.has_value()) {
            lua_pushinteger(L, as_signed(layer.value()));
            lua_setfield(L, -2, "layer");  // add layer to text
        }

        if (page_nb.has_value()) {
            lua_pushinteger(L, as_signed(page_nb.value()));
            lua_setfield(L, -2, "page");  // add page to text
        }

        lua_settable(L, -3);  // add stroke to returned table
    }
    return 1;
}

static void readImage(lua_State* L, ElementBatch& batch) {
    lua_getfield(L, -1, "path");
    lua_getfield(L, -2, "data");
    lua_getfield(L, -3, "x");
    lua_getfield(L, -4, "y");
    lua_getfield(L, -5, "maxWidth");
    lua_getfield(L, -6, "maxHeight");
    lua_getfield(L, -7, "scale");
    lua_getfield(L, -8, "aspectRatio");

    // stack now has the following:
    //   -9 = current img-params table
    //   -8 = filepath
    //   -7 = image data
    //   -6 = x coordinate
    //   -5 = y coordinate
    //   -4 = maxWidth (in pixel)
    //   -3 = maxHeight (in pixel)
    //   -2 = scale
    //   -1 = aspectRatio

    // fetch the parameters and check for validity. If parameter is invalid -> hard error
    double x = lua_isnil(L, -6) ? 0 : checkFinite(L, -6, "'x'");
    double y = lua_isnil(L, -5) ? 0 : checkFinite(L, -5, "'y'");

    int maxHeightParam = static_cast<int>(luaL_optinteger(L, -3, -1));
    if (maxHeightParam <= 0 && maxHeightParam != -1) {
        luaL_error(L, "Invalid height given, must be positive integer or -1 to deactivate manual setting.");
    }

    int maxWidthParam = static_cast<int>(luaL_optinteger(L, -4, -1));
    if (maxWidthParam <= 0 && maxWidthParam != -1) {
        luaL_error(L, "Invalid width given, must be positive integer or -1 to deactivate manual setting.");
    }

    double scale = lua_isnil(L, -2) ? 1 : checkPositive(L, -2, "'scale'");

    bool aspectRatio{true};
    if (!lua_isnil(L, -1)) {
        // use the typical lua version of booleans (everything different than false (any set value) is true)
        aspectRatio = lua_toboolean(L, -1);
    }

    const char* path = luaL_optstring(L, -8, nullptr);
    size_t dataLen = 0;
    const char* data = luaL_optlstring(L, -7, nullptr, &dataLen);
    if (!path && !data) {
        luaL_error(L, "no 'path' parameter and no image 'data' was provided.");
    }
    if (path && data) {
        luaL_error(L, "both 'path' parameter and image 'data' were provided. Only one should be specified. ");
    }

    Plugin* plugin = Plugin::getPluginFromLua(L);
    if (path && !plugin->hasPermission(xoj::plugin::Permission::FILES)) {
        bool outsideFolder = false;
        {
            xoj::plugin::PathCheck check = xoj::plugin::PathCheck::MISSING;
            (void)xoj::plugin::resolveInsidePluginFolder(plugin->getPath(), Util::fromGFilename(path), &check, true);
            outsideFolder = (check == xoj::plugin::PathCheck::OUTSIDE);
        }
        if (outsideFolder) {
            xoj::plugin::raisePermissionError(L, xoj::plugin::Permission::FILES,
                                              "app.addImages() with a path outside the plugin's folder");
        }
    }

    const auto failed = [&batch](std::string message) {
        batch.elements.push_back({nullptr, std::move(message), {}});  // soft error
    };
    const std::string name = path ? path : "<data>";

    std::unique_ptr<Image> img;
    if (path) {
        fs::path p;
        if (!plugin->hasPermission(xoj::plugin::Permission::FILES)) {
            auto inside =
                    xoj::plugin::resolveInsidePluginFolder(plugin->getPath(), Util::fromGFilename(path), nullptr, true);
            if (!inside) {
                failed("Error: file '" + name + "' does not exist.");
                return;
            }
            p = std::move(*inside);
        } else {
            p = fs::path(path);
        }
        if (p.empty() || !fs::exists(p)) {
            failed("Error: file '" + name + "' does not exist.");
            return;
        }

        img = ImageHandler::createImageFromFile(p);
        if (!img) {
            failed("Error: creating the image (" + name + ") failed.");
            return;
        }
    } else {  // data was provided instead
        img = std::make_unique<Image>();
        img->setImage(std::string(data, dataLen));
        if (img->renderBuffer().has_value()) {
            failed("Error: creating the image (" + name + ") failed.");
            return;
        }
    }

    auto [width, height] = img->getNaturalSize();
    if (width <= 0 || height <= 0) {
        failed("Error: creating the image (" + name + ") failed.");
        return;
    }

    // apply width/height parameter
    if (maxWidthParam != -1 && maxHeightParam != -1) {
        // both width and height are set
        if (aspectRatio) {
            double scale_y{static_cast<double>(maxHeightParam) / height};
            double scale_x{static_cast<double>(maxWidthParam) / width};
            double scale{std::min(scale_y, scale_x)};

            height *= scale;
            width *= scale;
        } else {
            width = maxWidthParam;
            height = maxHeightParam;
        }
    } else if (maxWidthParam != -1 && maxHeightParam == -1) {
        // maxHeight is set
        if (aspectRatio) {
            height = height / width * maxWidthParam;
        }
        width = maxWidthParam;
    } else if (maxHeightParam != -1 && maxWidthParam == -1) {
        // maxWidth is set
        if (aspectRatio) {
            width = width / height * maxHeightParam;
        }
        height = maxHeightParam;
    }

    // apply scale option
    width *= scale;
    height *= scale;

    // scale down keeping the current aspect ratio after the manual scaling to fit the image on the page
    // if the image already fits on the screen, no other scaling is applied here
    // already sets width/height in the image
    const PageRef page = batch.control->getCurrentPage();
    if (!page) {
        failed("Error: Inserting the image (" + name + ") failed.");
        return;
    }
    ImageHandler::automaticScaling(*img, {x, y, width, height}, page);

    batch.elements.push_back({std::move(img), {}, "Error: Inserting the image (" + name + ") failed."});
}

/**
 * Adds images from the provided paths or the provided image data on the current page on the current layer.
 *
 * @param opts {images:{path:string, data:string, x:number, y:number, maxHeight:number, maxWidth:number,
 * aspectRatio:boolean}[], allowUndoRedoAction:string}
 * @return lightuserdata|string[]
 *
 * Global parameters:
 *  - images table: array of image-parameter-tables
 *  - allowUndoRedoAction string: Decides how the change gets introduced into the undoRedo action list "individual",
 *    "grouped" or "none"
 *
 * Parameters per image:
 *  - path string: filepath to the image
 *    or
 * - data string: (file) content of the image (exactly one of path and data should be specified)
 *  - x number: x-Coordinate where to place the left upper corner of the image (default: 0)
 *  - y number: y-Coordinate where to place the left upper corner of the image (default: 0)
 *  scaling options:
 *  - maxWidth integer: sets the width of the image in pixels. If that is too large for the page the image gets scaled
 *    down keeping the aspect-ratio provided by maxWidth/maxHeight (default: -1)
 *  - maxHeight integer: sets the height of the image in pixels. If that is too large for the page the image gets scaled
 *    down keeping the aspect-ratio provided by maxWidth/maxHeight (default: -1)
 *  - aspectRatio boolean: should the image be scaled in the other dimension to preserve the aspect ratio? Is only set
 *    to false if the parameter is false, nil leads to the default value of true (default: true)
 *  - scale number: factor to apply to the both dimensions in the end after setting width/height (with/without
 *    keeping aspect ratio) (default: 1)
 *
 * Note about scaling:
 * If the maxHeight-, the maxWidth- as well as the aspectRatio-parameter are given, the image will fit into the
 * rectangle specified with maxHeight/maxWidth. To preserve the aspect ratio, one dimension will be smaller than
 * specified. Still, the scale parameter is applied after this width/height scaling and if after that the dimensions are
 * too large for the page, the image still gets scaled down afterwards.
 *
 * Returns a table with as many values as images were passed. A value of type lightuserdata represents the reference to
 * the image, while on error the value corresponding to the image will be a string with the error message. If the
 * parameters don't fit at all, a real lua error might be thrown immediately.
 *
 * Example 1: local refs = app.addImages{images={{path="/media/data/myImg.png", x=10, y=20, scale=2},
 *                                            {path="/media/data/myImg2.png", maxHeight=300, aspectRatio=true}},
 *                                    allowUndoRedoAction="grouped",
 *                                            }
 * Example 2: local refs = app.addImages{images={{data="<binary image data>", x=100, y=200, maxHeight=300,
 * maxWidth=400}}}
 */
static int applib_addImages(lua_State* L) {
    // Without a window, each image fails softly
    return addElements(L, Plugin::getPluginFromLua(L)->getControl(), "images", "Missing image table!", readImage);
}

/**
 * Puts a Lua Table of the Images (from the selection tool / selected layer / selected page / all document) onto the
 * stack. When called with "page" to retrieve all elements on the current page, it also adds a field "layer" for
 * the layer containing the element, and when called with "all" it additionally adds a field "page" containing its page
 * index together with its layer (all of them being indexed from 1).
 *
 * Is inverse to app.addImages
 *
 * @param type string "selection" or "layer" or "page" or "all"
 * @return {x:number, y:number, width:number, height:number, data:string, format:string, imageWidth:number,
 * imageHeight:number, ref:lightuserdata, page:number|nil, layer:number|nil}[] images
 *
 * Required argument: type ("selection" or "layer" or "page" or "all")
 *
 * Example: local images = app.getImages("selection")
 *
 * return value:
 * {
 *     {
 *         ["x"] = number,
 *         ["y"] = number,
 *         ["width"] = number,    (width when inserted into Xournal++)
 *         ["height"] = number,   (height when inserted into Xournal++)
 *         ["data"] = string,
 *         ["format"] = string,
 *         ["imageWidth"] = integer,
 *         ["imageHeight"] = integer,
 *         ["ref"] = userdata: 0x5f644c0700d0
 *         ["page"] = 1, -- Only present when called with "all"
 *         ["layer"] = 1, -- Only present when called with "all" or "page"
 *     },
 *     {
 *         ...
 *     },
 *     ...
 * }
 */
static int applib_getImages(lua_State* L) {
    std::string type = luaL_checkstring(L, 1);
    Control* control = controlWithWindow(L);

    // Discard any extra arguments passed in
    lua_settop(L, 1);

    auto lock = std::shared_lock(*control->getDocument());
    const auto& [err, elements] = getElementsFromHelper(control, type, ELEMENT_IMAGE);
    if (err.has_value()) {
        return luaLErrorAfterUnlock(L, lock, err.value());
    }

    lua_newtable(L);  // create table of all images
    int currImageNo = 0;

    for (const auto [e, page_nb, layer]: elements) {
        auto* im = static_cast<const Image*>(e);
        lua_pushinteger(L, ++currImageNo);  // index for later (settable)
        lua_newtable(L);                    // create table for current image


        auto [x, y] = im->getOrigin();
        // "x": number
        lua_pushnumber(L, x);
        lua_setfield(L, -2, "x");

        // "y": number
        lua_pushnumber(L, y);
        lua_setfield(L, -2, "y");

        const auto& box = im->getBoundingBox();
        // "width": number
        lua_pushnumber(L, box.width);
        lua_setfield(L, -2, "width");

        // "height": number
        lua_pushnumber(L, box.height);
        lua_setfield(L, -2, "height");

        // data: string (can be optimized via lual_Buffer)
        lua_pushlstring(L, reinterpret_cast<const char*>(im->getRawData()), im->getRawDataLength());
        lua_setfield(L, -2, "data");

        // format: string
        if (const std::string_view fmt = im->getImageFormatName(); !fmt.empty()) {
            lua_pushlstring(L, fmt.data(), fmt.size());
        } else if (GdkPixbufFormat* gdkFmt = im->getImageFormat()) {
            gchar* name = gdk_pixbuf_format_get_name(gdkFmt);
            lua_pushstring(L, name ? name : "");
            g_free(name);
        } else {
            lua_pushstring(L, "");
        }
        lua_setfield(L, -2, "format");

        auto imageSize = im->getNaturalSize();
        // image width: integer
        lua_pushinteger(L, round_cast<int>(imageSize.width));
        lua_setfield(L, -2, "imageWidth");
        // image height: integer
        lua_pushinteger(L, round_cast<int>(imageSize.height));
        lua_setfield(L, -2, "imageHeight");

        lua_pushlightuserdata(L, const_cast<void*>(static_cast<const void*>(im)));
        lua_setfield(L, -2, "ref");

        if (layer.has_value()) {
            lua_pushinteger(L, as_signed(layer.value()));
            lua_setfield(L, -2, "layer");  // add layer to text
        }

        if (page_nb.has_value()) {
            lua_pushinteger(L, as_signed(page_nb.value()));
            lua_setfield(L, -2, "page");  // add page to text
        }

        lua_settable(L, -3);  // add image to table
    }
    return 1;
}

/**
 * Clears a selection by releasing its elements to the current layer.
 *
 * Example: app.clearSelection()
 *
 */
static int applib_clearSelection(lua_State* L) {
    Control* control = controlWithWindow(L);
    XournalView* xournal = control->getWindow()->getXournal();
    xournal->clearSelection();
    return 0;
}

/**
 * Adds those elements from the current layer to the current selection,
 * whose addresses are in refs. If there is no selection create one.
 *
 * @param refs lightuserdata[] references to elements from the current layer
 *
 * Required argument: refs
 *
 * Example: local refs = app.addStrokes( <some stroke data> )
 *          app.addToSelection(refs)
 *
 */
static int applib_addToSelection(lua_State* L) {
    Control* control = controlWithWindow(L);
    lua_settop(L, 1);
    luaL_checktype(L, 1, LUA_TTABLE);

    PageRef page = control->getCurrentPage();
    if (!page) {
        return luaL_error(L, "No page!");
    }
    XournalView* xournal = control->getWindow()->getXournal();
    XojPageView* view = xournal->getViewFor(control->getCurrentPageNo());

    std::unordered_set<void*> refs;
    // stack now contains: -1 => table
    lua_pushnil(L);
    // stack now contains: -1 => nil; -2 => table
    while (lua_next(L, -2)) {
        // stack now contains: -1 => value; -2 => key; -3 => table
        void* ref = lua_touserdata(L, -1);
        refs.emplace(ref);
        lua_pop(L, 1);
        // stack now contains: -1 => key; -2 => table
    }
    // stack now contains: -1 => table
    lua_pop(L, 1);  // Stack is now the same as it was on entry to this function

    InsertionOrderRef insertionOrder;
    insertionOrder.reserve(refs.size());
    Layer* layer = page->getSelectedLayer();
    Element::Index pos = 0;
    for (auto&& e: layer->getElementsView()) {
        if (refs.count(const_cast<void*>(static_cast<const void*>(e)))) {
            insertionOrder.emplace_back(e, pos);
        }
        ++pos;
    }
    if (insertionOrder.empty()) {
        return 0;  // an existing selection stays as it is
    }

    // A selection holds elements of one layer: one of another page or layer is finished first
    EditSelection* sel = xournal->getSelection();
    if (sel && (sel->getSourcePage() != page || sel->getSourceLayer() != layer)) {
        xournal->clearSelection();
        sel = nullptr;
    }

    auto newSel = sel ? SelectionFactory::addElementsFromActiveLayer(control, sel, insertionOrder) :
                        SelectionFactory::createFromElementsOnActiveLayer(control, page, view, insertionOrder);
    xournal->setSelection(newSel.release());

    return 0;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::elementsFunctions[] = {
        {"addStrokes", applib_addStrokes, xoj::plugin::Permission::EDIT, xoj::plugin::api::NOT_IN_EDIT},
        {"addSplines", applib_addSplines, xoj::plugin::Permission::EDIT, xoj::plugin::api::NOT_IN_EDIT},
        {"addImages", applib_addImages, xoj::plugin::Permission::EDIT, xoj::plugin::api::NOT_IN_EDIT},
        {"addTexts", applib_addTexts, xoj::plugin::Permission::EDIT, xoj::plugin::api::NOT_IN_EDIT},
        {"addLinks", applib_addLinks, xoj::plugin::Permission::EDIT, xoj::plugin::api::NOT_IN_EDIT},
        {"addToSelection", applib_addToSelection, xoj::plugin::Permission::EDIT, xoj::plugin::api::NOT_IN_EDIT},
        {"clearSelection", applib_clearSelection, xoj::plugin::Permission::EDIT, xoj::plugin::api::NOT_IN_EDIT},
        {"getStrokes", applib_getStrokes, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"getElementCount", applib_getElementCount, xoj::plugin::Permission::NONE,
         xoj::plugin::api::ApiReg::InEdit::YES, xoj::plugin::api::IN_DRAW},
        {"getImages", applib_getImages, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"getTexts", applib_getTexts, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"getLinks", applib_getLinks, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {nullptr, nullptr}};

#endif
