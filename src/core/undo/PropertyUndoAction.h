/*
 * Xournal++
 *
 * Undo action for changed properties of elements: color, width, font, ... (see model/kinds/ElementKind.h)
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>       // for string
#include <string_view>  // for string_view
#include <variant>      // for variant
#include <vector>       // for vector

#include "model/PageRef.h"            // for PageRef
#include "model/kinds/ElementKind.h"  // for PropertyValue, PropertyMemoryPtr
#include "util/Range.h"               // for Range

#include "UndoAction.h"  // for UndoAction

class Element;

/// Changes the elements and remembers how they were. One step for any number of elements and properties, on one page.
class PropertyUndoAction: public UndoAction {
public:
    explicit PropertyUndoAction(const PageRef& page);
    ~PropertyUndoAction() override;

    // The caller has the lock for these. They return whether the element is another one now: if not, there is nothing
    // to undo. `property` is one that the element has.

    /// Also false if the value is none for this property
    bool set(Element& e, const xoj::kinds::Property& property, const xoj::kinds::PropertyValue& value);
    /// The same with the name. False if the element does not have the property, or if it can only be read
    bool set(Element& e, std::string_view name, const xoj::kinds::PropertyValue& value);
    /// See Property::add
    bool add(Element& e, const xoj::kinds::Property& property, double difference);

    bool empty() const;

    /// The text of the step, instead of that of a property
    void setText(std::string text);
    /// A mixed step is named after an element of this kind, if there is one
    void nameAfter(std::string_view kindId);

    bool takeBack(const DocumentWrite& write) override;
    bool repeat(const DocumentWrite& write) override;
    void tell(Control* control) override;
    /// That of a property which was changed: the first one of the element whose kind comes first, see nameAfter()
    std::string getText() override;

private:
    /// What a property was: its value, if that is enough to put it back
    using State = std::variant<xoj::kinds::PropertyValue, xoj::kinds::PropertyMemoryPtr>;
    struct Entry {
        Element* element;
        const xoj::kinds::Property* property;
        State before;
        State after;
    };
    static State stateOf(const Element& e, const xoj::kinds::Property& property);
    static bool same(const State& a, const State& b);
    void put(const Entry& entry, const State& state);

    template <class Change>
    bool change(Element& e, const xoj::kinds::Property& property, Change change);

    std::vector<Entry> entries;
    std::string text;
    std::string preferredKind;
    Range changed;
};
