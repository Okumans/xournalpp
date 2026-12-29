#include "ActionDatabase.h"

#include <array>
#include <type_traits>
#include <utility>

#include <gobject/gsignal.h>

#include "control/Control.h"
#include "gui/MainWindow.h"
#include "gui/XournalView.h"
#include "util/GVariantTemplate.h"
#include "util/safe_casts.h"  // for to_underlying Todo(cpp20) remove

#include "ActionProperties.h"

#ifdef DEBUG_ACTION_DB
#define START_ROW "   * " << std::left << std::setw(30) << std::boolalpha << Action_toString(a)
#endif

template <Action a, class U = void>
struct InitiallyEnabled {
    static inline void setup(ActionDatabase* db, Control*) { db->enableAction(a, true); }
};
template <Action a>
struct InitiallyEnabled<a, std::void_t<decltype(&ActionProperties<a>::initiallyEnabled)>> {
    static inline void setup(ActionDatabase* db, Control* ctrl) {
        db->enableAction(a, ActionProperties<a>::initiallyEnabled(ctrl));
    }
};


template <Action a, class U = void>
struct EditsText: std::false_type {};
template <Action a>
struct EditsText<a, std::void_t<decltype(&ActionProperties<a>::editsText)>>:
        std::bool_constant<ActionProperties<a>::editsText> {};

template <size_t... As>
static constexpr auto editsTextTable(std::index_sequence<As...>) {
    return std::array<bool, sizeof...(As)>{EditsText<static_cast<Action>(As)>::value...};
}

bool ActionDatabase::isTextEditingAction(std::string_view detailedName) {
    static constexpr auto table =
            editsTextTable(std::make_index_sequence<xoj::to_underlying(Action::ENUMERATOR_COUNT)>());
    detailedName = detailedName.substr(0, detailedName.find_first_of("(:"));  // without a target
    detailedName.remove_prefix(detailedName.find('.') + 1);                   // without "win." or "app."
    const auto action = Action_fromString(detailedName);
    return action && table[static_cast<size_t>(*action)];
}

enum class DocumentEditKind : uint8_t {
    NEVER,
    ALWAYS,
    WHEN_SELECTED_OR_TEXT,
};

template <Action a>
static constexpr auto documentEditKind() -> DocumentEditKind {
    if constexpr (requires { ActionProperties<a>::editsDocument; }) {
        return ActionProperties<a>::editsDocument ? DocumentEditKind::ALWAYS : DocumentEditKind::NEVER;
    } else if constexpr (requires { ActionProperties<a>::editsDocumentWhenSelectedOrText; }) {
        return ActionProperties<a>::editsDocumentWhenSelectedOrText ? DocumentEditKind::WHEN_SELECTED_OR_TEXT :
                                                                      DocumentEditKind::NEVER;
    } else {
        return DocumentEditKind::NEVER;
    }
}

template <size_t... As>
static constexpr auto editsDocumentTable(std::index_sequence<As...>) {
    return std::array<DocumentEditKind, sizeof...(As)>{documentEditKind<static_cast<Action>(As)>()...};
}

bool ActionDatabase::editsDocument(Action a, const Control* control) {
    static constexpr auto table =
            editsDocumentTable(std::make_index_sequence<xoj::to_underlying(Action::ENUMERATOR_COUNT)>());
    const DocumentEditKind kind = table[static_cast<size_t>(a)];
    if (kind == DocumentEditKind::ALWAYS) {
        return true;
    }
    if (kind == DocumentEditKind::WHEN_SELECTED_OR_TEXT) {
        if (!control) {
            return true;
        }
        const MainWindow* win = control->getWindow();
        const XournalView* xournal = win ? win->getXournal() : nullptr;
        return xournal && (xournal->getSelection() != nullptr || xournal->getTextEditor() != nullptr);
    }
    return false;
}

template <Action a, class U = void>
struct RequiresUserAction: std::false_type {};
template <Action a>
struct RequiresUserAction<a, std::void_t<decltype(&ActionProperties<a>::requiresUserAction)>>:
        std::bool_constant<ActionProperties<a>::requiresUserAction> {};

template <size_t... As>
static constexpr auto requiresUserActionTable(std::index_sequence<As...>) {
    return std::array<bool, sizeof...(As)>{RequiresUserAction<static_cast<Action>(As)>::value...};
}

bool ActionDatabase::requiresUserAction(Action a) {
    static constexpr auto table =
            requiresUserActionTable(std::make_index_sequence<xoj::to_underlying(Action::ENUMERATOR_COUNT)>());
    return table[static_cast<size_t>(a)];
}


/// The values of the enumerations which actions use
template <class T>
struct EnumRange;
template <>
struct EnumRange<ToolType> {
    static constexpr guint64 first = TOOL_PEN, last = TOOL_END_ENTRY - 1;
};
template <>
struct EnumRange<ToolSize> {
    static constexpr guint64 first = TOOL_SIZE_VERY_FINE, last = TOOL_SIZE_VERY_THICK;
};
template <>
struct EnumRange<EraserType> {
    static constexpr guint64 first = ERASER_TYPE_NONE, last = ERASER_TYPE_DELETE_STROKE;
};
template <>
struct EnumRange<TextAlignment::Value> {
    static constexpr guint64 first = TextAlignment::LEFT, last = TextAlignment::RIGHT;
};
template <>
struct EnumRange<EditSelection::OrderChange> {
    static constexpr guint64 first = 0, last = static_cast<guint64>(EditSelection::OrderChange::SendToBack);
};

template <>
struct EnumRange<xoj::align::AlignEdge> {
    static constexpr guint64 first = 0, last = static_cast<guint64>(xoj::align::AlignEdge::BOTH);
};
template <>
struct EnumRange<xoj::align::AlignTo> {
    static constexpr guint64 first = 0, last = static_cast<guint64>(xoj::align::AlignTo::PAGE);
};
template <>
struct EnumRange<xoj::align::SpaceAxis> {
    static constexpr guint64 first = 0, last = static_cast<guint64>(xoj::align::SpaceAxis::DOWN);
};

template <class T, class U = void>
struct HasEnumRange: std::false_type {};
template <class T>
struct HasEnumRange<T, std::void_t<decltype(EnumRange<T>::last)>>: std::true_type {};

/// The type of the values an action is given
template <Action a, class U = void>
struct ValueType {
    using type = void;
};
template <Action a>
struct ValueType<a, std::void_t<typename ActionProperties<a>::parameter_type>> {
    using type = typename ActionProperties<a>::parameter_type;
};
template <Action a>
struct ValueType<a, std::enable_if_t<!has_param<a>() && has_state<a>()>> {
    using type = typename ActionProperties<a>::state_type;
};

/// ActionProperties<a>::accepts if there is one, else the range of an enumeration
template <Action a, class U = void>
struct AcceptedValues {
    static bool accepts(GVariant* value) {
        using T = typename ValueType<a>::type;
        if constexpr (HasEnumRange<T>::value) {
            if (!g_variant_is_of_type(value, G_VARIANT_TYPE_UINT64)) {
                return false;
            }
            const guint64 n = g_variant_get_uint64(value);
            return n >= EnumRange<T>::first && n <= EnumRange<T>::last;
        } else {
            return true;
        }
    }
};
template <Action a>
struct AcceptedValues<a, std::void_t<decltype(&ActionProperties<a>::accepts)>> {
    static bool accepts(GVariant* value) { return ActionProperties<a>::accepts(value); }
};

template <size_t... As>
static constexpr auto acceptsTable(std::index_sequence<As...>) {
    return std::array<bool (*)(GVariant*), sizeof...(As)>{&AcceptedValues<static_cast<Action>(As)>::accepts...};
}

bool ActionDatabase::acceptsValue(Action a, GVariant* value) {
    static constexpr auto table =
            acceptsTable(std::make_index_sequence<xoj::to_underlying(Action::ENUMERATOR_COUNT)>());
    return table[static_cast<size_t>(a)](value);
}

/// What the actions' signals are connected to
template <Action a>
static void checkedCallback(GSimpleAction* action, GVariant* value, Control* control) {
    if (value && !ActionDatabase::acceptsValue(a, value)) {
        g_warning("Ignoring a value out of range for the action \"%s\"", Action_toString(a));
        return;
    }
    // No command edits the document while the eraser or the vertical space tool hold elements of it
    control->endGesturesHoldingElements();
    ActionProperties<a>::callback(action, value, control);
}


class ActionDatabase::Populator {
    /// Choose the right action namespace
    template <Action a, class U = void>
    struct ActionNamespace {
        static constexpr auto ACTION_NAMESPACE = "win.";
        static void addToActionMap(ActionDatabase* db) {
            g_action_map_add_action(G_ACTION_MAP(db->win), G_ACTION(db->gActions[a].get()));
        }
    };
    template <Action a>
    struct ActionNamespace<
            a, std::enable_if_t<std::is_same_v<typename ActionProperties<a>::app_namespace, std::true_type>, void>> {
        static constexpr auto ACTION_NAMESPACE = "app.";
        static void addToActionMap(ActionDatabase* db) {
            g_action_map_add_action(G_ACTION_MAP(gtk_window_get_application(GTK_WINDOW(db->win))),
                                    G_ACTION(db->gActions[a].get()));
        }
    };

    /**
     * Accelerators<a>::setup(ctrl); will setup the accelerators listed in ActionProperties<a>::accelerators (if any)
     */
    template <Action a, class U = void>
    struct Accelerators {
        static inline void setup(Control*) {}
    };
    template <Action a>
    struct Accelerators<a, std::void_t<decltype(&ActionProperties<a>::accelerators)>> {
        static_assert(std::is_array_v<decltype(ActionProperties<a>::accelerators)>);
        static_assert(
                std::is_same_v<std::remove_extent_t<decltype(ActionProperties<a>::accelerators)>, const char* const>);
        static_assert(
                ActionProperties<a>::accelerators[std::extent_v<decltype(ActionProperties<a>::accelerators)> - 1] ==
                        nullptr,
                "ActionProperties<a>::accelerators must be null terminated");

        static inline void setup(Control* ctrl) {
            // Todo(cpp20) constexpr this concatenation
            std::string fullActionName = ActionNamespace<a>::ACTION_NAMESPACE;
            fullActionName += Action_toString(a);
            gtk_application_set_accels_for_action(GTK_APPLICATION(gtk_window_get_application(ctrl->getGtkWindow())),
                                                  fullActionName.c_str(), ActionProperties<a>::accelerators);
        }
    };

    template <Action a>
    static inline void finishSetup(ActionDatabase* db, const char* signal) {
        g_signal_connect(G_OBJECT(db->gActions[a].get()), signal, G_CALLBACK(checkedCallback<a>), db->control);
        ActionNamespace<a>::addToActionMap(db);
        // g_action_map_add_action(G_ACTION_MAP(db->win), G_ACTION(db->gActions[a].get()));
        Accelerators<a>::setup(db->control);
        InitiallyEnabled<a>::setup(db, db->control);
    }

    // Actions without state or parameter
    template <Action a, std::enable_if_t<!has_param<a>() && !has_state<a>(), bool> = true>
    static void assign(ActionDatabase* db) {

        ACTIONDB_PRINT_DEBUG(START_ROW << " |               |            |");

        db->gActions[a].reset(g_simple_action_new(Action_toString(a), nullptr), xoj::util::adopt);

        finishSetup<a>(db, "activate");
    }

    // Actions with parameter but no state
    template <Action a, std::enable_if_t<has_param<a>() && !has_state<a>(), bool> = true>
    static void assign(ActionDatabase* db) {

        ACTIONDB_PRINT_DEBUG(START_ROW << " |               | type = \""
                                       << (const char*)gVariantType<typename ActionProperties<a>::parameter_type>()
                                       << "\" |");

        db->gActions[a].reset(
                g_simple_action_new(Action_toString(a), gVariantType<typename ActionProperties<a>::parameter_type>()),
                xoj::util::adopt);

        finishSetup<a>(db, "activate");
    }

    // Actions with a state but no parameter
    template <Action a, std::enable_if_t<!has_param<a>() && has_state<a>(), bool> = true>
    static void assign(ActionDatabase* db) {

        ACTIONDB_PRINT_DEBUG(START_ROW << " | \""
                                       << (const char*)gVariantType<typename ActionProperties<a>::state_type>()
                                       << "\" = " << std::setw(7) << ActionProperties<a>::initialState(db->control)
                                       << " |            |");

        db->gActions[a].reset(g_simple_action_new_stateful(Action_toString(a), nullptr,
                                                           makeGVariant<typename ActionProperties<a>::state_type>(
                                                                   ActionProperties<a>::initialState(db->control))),
                              xoj::util::adopt);

        finishSetup<a>(db, "change-state");
    }

    // Actions with both state and parameter (with matching type)
    template <Action a, std::enable_if_t<has_param<a>() && has_state<a>(), bool> = true>
    static void assign(ActionDatabase* db) {
        static_assert(
                std::is_same_v<typename ActionProperties<a>::state_type, typename ActionProperties<a>::parameter_type>);

        ACTIONDB_PRINT_DEBUG(
                START_ROW << " | \"" << (const char*)gVariantType<typename ActionProperties<a>::state_type>()
                          << "\" = " << std::setw(7) << ActionProperties<a>::initialState(db->control) << " | type = \""
                          << (const char*)gVariantType<typename ActionProperties<a>::state_type>() << "\" |");

        db->gActions[a].reset(g_simple_action_new_stateful(Action_toString(a),
                                                           gVariantType<typename ActionProperties<a>::state_type>(),
                                                           makeGVariant<typename ActionProperties<a>::state_type>(
                                                                   ActionProperties<a>::initialState(db->control))),
                              xoj::util::adopt);

        finishSetup<a>(db, "change-state");
    }

    template <size_t... As>
    static void populateImpl(std::index_sequence<As...>, ActionDatabase* db) {
        ((assign<static_cast<Action>(As)>(db)), ...);
    }


public:
    static void populate(ActionDatabase* db);
};

void ActionDatabase::Populator::populate(ActionDatabase* db) {
    ACTIONDB_PRINT_DEBUG("Populating ActionDatabase:");
    ACTIONDB_PRINT_DEBUG("        ACTION NAME:                |  STATE INIT   | PARAM TYPE |");

    populateImpl(std::make_index_sequence<xoj::to_underlying(Action::ENUMERATOR_COUNT)>(), db);
}

ActionDatabase::ActionDatabase(Control* control):
        control(control), win(GTK_APPLICATION_WINDOW(control->getWindow()->getWindow())) {
    Populator::populate(this);
}

ActionDatabase::~ActionDatabase() {
    for (auto& a: gActions) {
        /**
         * The GAction's might still be referenced elsewhere (e.g. by the GtkApplicationWindow), so we need to
         * disconnect the signals in case a callback is called and the Control instance has been destroyed
         */
        g_signal_handlers_disconnect_by_data(a.get(), control);
    }
}


void ActionDatabase::enableAction(Action action, bool enable) {
    xoj_assert(gActions[action]);
    wantedEnabled[action] = enable;
    g_simple_action_set_enabled(gActions[action].get(), enable && !blocked);
    ACTIONDB_PRINT_DEBUG((enable ? "Enabling Action \"" : "Disabling Action\"") << Action_toString(action) << "\"");
}

auto ActionDatabase::getAction(Action a) const -> ActionRef { return gActions[a]; }

bool ActionDatabase::isActionEnabled(Action a) const {
    xoj_assert(gActions[a]);
    return g_action_get_enabled(G_ACTION(gActions[a].get()));
}

void ActionDatabase::setBlocked(bool block) {
    blocked = block;
    for (size_t i = 0; i < xoj::to_underlying(Action::ENUMERATOR_COUNT); ++i) {
        const auto a = static_cast<Action>(i);
        g_simple_action_set_enabled(gActions[a].get(), wantedEnabled[a] && !blocked);
    }
}
