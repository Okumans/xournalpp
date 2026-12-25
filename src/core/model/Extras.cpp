#include "Extras.h"

namespace xoj {

Extras::Extras(List list): list(list.empty() ? nullptr : std::make_unique<const List>(std::move(list))) {}

Extras::Extras(const Extras& other): list(other.list ? std::make_unique<const List>(*other.list) : nullptr) {}

Extras& Extras::operator=(const Extras& other) {
    if (this != &other) {
        list = other.list ? std::make_unique<const List>(*other.list) : nullptr;
    }
    return *this;
}

auto Extras::get() const -> const List& {
    static const List NONE;
    return list ? *list : NONE;
}

}  // namespace xoj
