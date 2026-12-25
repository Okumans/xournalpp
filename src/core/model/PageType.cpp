#include "PageType.h"

PageType::PageType(): format(PageTypeFormat::Lined) {}

PageType::PageType(PageTypeFormat format): format(format) {}

PageType::PageType(const PageType& other) = default;

PageType::~PageType() = default;

/**
 * Compare Operator
 */
auto PageType::operator==(const PageType& other) const -> bool {
    return this->config == other.config && this->format == other.format && this->unknownStyle == other.unknownStyle;
}
auto PageType::operator!=(const PageType& other) const -> bool { return !(*this == other); }

/**
 * PDF background
 */
auto PageType::isPdfPage() const -> bool { return this->format == PageTypeFormat::Pdf; }

/**
 * Image Background
 */
auto PageType::isImagePage() const -> bool { return this->format == PageTypeFormat::Image; }

/**
 * Special background
 */
auto PageType::isSpecial() const -> bool {
    return this->format == PageTypeFormat::Pdf || this->format == PageTypeFormat::Image;
}
