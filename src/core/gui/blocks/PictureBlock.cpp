/*
 * Xournal++
 *
 * The block "picture": never larger than it is, and never wider than the panel
 *
 * @license GNU GPLv2 or later
 */

#include <string>   // for string
#include <utility>  // for move

#include <gtk/gtk.h>

#include "util/raii/GObjectSPtr.h"  // for WidgetSPtr

#include "BlockReader.h"  // for BlockReader
#include "Kinds.h"        // for PICTURE_BLOCK
#include "PictureView.h"  // for newPictureView, showPicture

namespace xoj::blocks {
namespace {

constexpr size_t MAX_LABEL = 200;

/// The picture, or its words if the panel has no room for it any more
class PictureWidget final: public BlockWidget {
public:
    PictureWidget():
            box(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), xoj::util::adopt),
            view(newPictureView()),
            words(gtk_label_new(nullptr)) {
        gtk_label_set_wrap(GTK_LABEL(words), true);
        gtk_label_set_wrap_mode(GTK_LABEL(words), PANGO_WRAP_WORD_CHAR);
        gtk_widget_add_css_class(words, "blocks-dimmed");
        gtk_widget_add_css_class(words, "blocks-reading");
        gtk_box_append(GTK_BOX(box.get()), view);
        gtk_box_append(GTK_BOX(box.get()), words);
    }
    GtkWidget* widget() const override { return box.get(); }
    void update(const Block& now) override;
    void setAlign(Align align) override {
        setPictureAlign(view, align);
        gtk_label_set_xalign(GTK_LABEL(words), align == Align::CENTER ? 0.5F : align == Align::END ? 1.0F : 0.0F);
    }

private:
    xoj::util::WidgetSPtr box;
    GtkWidget* view;
    GtkWidget* words;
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
    const bool shown = static_cast<bool>(block.picture.pixels);
    showPicture(view, block.picture, block.label);
    gtk_label_set_text(GTK_LABEL(words), block.label.c_str());
    gtk_widget_set_visible(view, shown);
    gtk_widget_set_visible(words, !shown);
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
