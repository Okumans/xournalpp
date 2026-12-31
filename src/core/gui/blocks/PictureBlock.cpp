/*
 * Xournal++
 *
 * The block "picture": never larger than it is, and never wider than the panel
 *
 * @license GNU GPLv2 or later
 */

#include <memory>   // for shared_ptr, weak_ptr
#include <string>   // for string
#include <utility>  // for move

#include <gtk/gtk.h>

#include "util/raii/GObjectSPtr.h"  // for WidgetSPtr

#include "BlockReader.h"  // for BlockReader
#include "Kinds.h"        // for PICTURE_BLOCK
#include "Layout.h"       // for STEPS
#include "PictureView.h"  // for newPictureView, showPicture

namespace xoj::blocks {
namespace {

constexpr size_t MAX_LABEL = 200;

/// The picture, or its words if the panel has no room for it any more, or a small sign and its words if the file turns
/// out to be damaged
class PictureWidget final: public BlockWidget {
public:
    PictureWidget():
            box(gtk_box_new(GTK_ORIENTATION_VERTICAL, STEPS[SM].pixels), xoj::util::adopt),
            view(newPictureView()),
            sign(gtk_image_new_from_icon_name("image-missing-symbolic")),
            words(gtk_label_new(nullptr)) {
        gtk_label_set_wrap(GTK_LABEL(words), true);
        gtk_label_set_wrap_mode(GTK_LABEL(words), PANGO_WRAP_WORD_CHAR);
        gtk_widget_add_css_class(words, "blocks-dimmed");
        gtk_widget_add_css_class(words, "blocks-reading");
        gtk_widget_add_css_class(sign, "blocks-dimmed");
        gtk_box_append(GTK_BOX(box.get()), view);
        gtk_box_append(GTK_BOX(box.get()), sign);
        gtk_box_append(GTK_BOX(box.get()), words);
    }
    GtkWidget* widget() const override { return box.get(); }
    void update(const Block& now) override;
    void setAlign(Align align) override {
        setPictureAlign(view, align);
        gtk_label_set_xalign(GTK_LABEL(words), align == Align::CENTER ? 0.5F : align == Align::END ? 1.0F : 0.0F);
        gtk_widget_set_halign(sign, align == Align::CENTER ? GTK_ALIGN_CENTER :
                                    align == Align::END    ? GTK_ALIGN_END :
                                                             GTK_ALIGN_START);
    }

private:
    /// Which of the three is to be seen
    void arrange() {
        const bool broken = picture && picture.source->isBroken();
        const bool shown = picture && !broken;
        gtk_widget_set_visible(view, shown);
        gtk_widget_set_visible(sign, broken);
        gtk_widget_set_visible(words, !shown);
    }

    xoj::util::WidgetSPtr box;
    GtkWidget* view;
    GtkWidget* sign;
    GtkWidget* words;
    Picture picture;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);  ///< For what waits for a picture
};

class PictureBlock final: public Block {
public:
    PictureBlock(Picture picture, std::string label): picture(std::move(picture)), label(std::move(label)) {}
    std::unique_ptr<BlockWidget> makeWidget(BlockHost&, const std::string&,
                                            const std::shared_ptr<BlockState>&) const override {
        return std::make_unique<PictureWidget>();
    }

    const Picture picture;  ///< Without pixels if it is not shown
    const std::string label;
};

void PictureWidget::update(const Block& now) {
    const auto& block = static_cast<const PictureBlock&>(now);
    const bool another = picture.source != block.picture.source;
    picture = block.picture;
    showPicture(view, picture, block.label);
    gtk_label_set_text(GTK_LABEL(words), block.label.c_str());
    arrange();
    // Once for each picture, however often the content is set while it is being unpacked
    if (another && picture && !picture.pixels()) {
        picture.source->whenDone([this, live = std::weak_ptr<bool>(alive)](bool) {
            if (!live.expired()) {
                arrange();
                gtk_widget_queue_resize(view);
                gtk_widget_queue_draw(view);
            }
        });
    }
}

std::shared_ptr<Block> readPicture(BlockReader& reader) {
    auto picture = reader.source.takeImage("image");
    const auto label = reader.source.takeText("label", MAX_LABEL, false);
    reader.require(picture.has_value(), "a picture needs \"image\", from xoj.image()");
    reader.require(label.has_value(), "a picture needs \"label\"");
    if (picture && !reader.totals.pictures.take(*picture)) {
        picture.reset();
    }
    return std::make_shared<PictureBlock>(picture.value_or(Picture{}), label.value_or(""));
}

}  // namespace

const BlockKind PICTURE_BLOCK = {"picture", readPicture};

}  // namespace xoj::blocks
