#include "SidebarPreviewPicture.h"

#include <utility>  // for exchange, move

auto SidebarPreviewPicture::get() const -> Miniature {
    std::lock_guard lock(this->mutex);
    return this->miniature;
}

auto SidebarPreviewPicture::exchange(Miniature next) -> Miniature {
    std::lock_guard lock(this->mutex);
    return std::exchange(this->miniature, std::move(next));
}

void SidebarPreviewPicture::setPlaceholder(Miniature placeholder) {
    std::lock_guard lock(this->mutex);
    if (!this->miniature.surface) {
        this->miniature = std::move(placeholder);
        this->miniature.version = 0;
    }
}

void SidebarPreviewPicture::removePlaceholder() {
    std::lock_guard lock(this->mutex);
    if (this->miniature.version == 0) {
        this->miniature = {};
    }
}

void SidebarPreviewPicture::queueDraw() const {
    if (this->widget) {
        gtk_widget_queue_draw(this->widget);
    }
}
