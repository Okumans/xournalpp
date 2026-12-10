#include "LinkDialog.h"

#include <algorithm>
#include <cctype>

#include <pango/pango.h>

#include "control/Control.h"           // for Control
#include "gui/Builder.h"               // for Builder
#include "gui/GladeSearchpath.h"       // for GladeSearchPath
#include "util/glib_casts.h"           // for wrap_for_g_callback_v
#include "util/raii/CStringWrapper.h"  // for OwnedCString

constexpr auto UI_FILE = "linkDialog.ui";
constexpr auto UI_DIALOG_NAME = "linkDialog";

// Matches item order in linkDialog.ui (cbLinkPrefix):
// 0: http://, 1: https://, 2: mailto:, 3: file://, 4: <custom>
static URLPrefix indexToPrefix(guint idx) {
    switch (idx) {
        case 0:
            return URLPrefix::HTTP;
        case 1:
            return URLPrefix::HTTPS;
        case 2:
            return URLPrefix::MAILTO;
        case 3:
            return URLPrefix::FILE;
        case 4:
        default:
            return URLPrefix::NONE;
    }
}

static guint prefixToIndex(URLPrefix prefix) {
    switch (prefix) {
        case URLPrefix::HTTP:
            return 0;
        case URLPrefix::HTTPS:
            return 1;
        case URLPrefix::MAILTO:
            return 2;
        case URLPrefix::FILE:
            return 3;
        case URLPrefix::NONE:
        default:
            return 4;
    }
}

static void okButtonClicked(GtkButton*, LinkDialog* dialog) { dialog->okButtonPressed(); }
static void cancelButtonClicked(GtkButton*, LinkDialog* dialog) { dialog->cancelButtonPressed(); }
static void layoutToggledLeft(GtkButton*, LinkDialog* dialog) { dialog->layoutToggled(TextAlignment::LEFT); };
static void layoutToggledCenter(GtkButton*, LinkDialog* dialog) { dialog->layoutToggled(TextAlignment::CENTER); };
static void layoutToggledRight(GtkButton*, LinkDialog* dialog) { dialog->layoutToggled(TextAlignment::RIGHT); };
static void urlPrefixChangedClb(GObject* source, GParamSpec*, LinkDialog* dialog) {
    dialog->urlPrefixChanged(GTK_DROP_DOWN(source));
};

LinkDialog::LinkDialog(Control* control, std::function<void(LinkDialog*)> callbackOK,
                       std::function<void()> callbackCancel):
        callbackOK(std::move(callbackOK)), callbackCancel(std::move(callbackCancel)) {

    Builder builder(control->getGladeSearchPath(), UI_FILE);

    this->linkDialog.reset(GTK_WINDOW(builder.get(UI_DIALOG_NAME)));

    this->textInput = GTK_TEXT_VIEW(builder.get("inpLinkEditText"));
    this->urlInput = GTK_ENTRY(builder.get("inpLinkEditURL"));
    auto* okButton = GTK_BUTTON(builder.get("btOk"));
    auto* cancelButton = GTK_BUTTON(builder.get("btCancel"));

    this->fontButton = GTK_FONT_DIALOG_BUTTON(builder.get("btnFontChooser"));

    this->layoutLeft = GTK_TOGGLE_BUTTON(builder.get("btnLeftLayout"));
    this->layoutCenter = GTK_TOGGLE_BUTTON(builder.get("btnCenterLayout"));
    this->layoutRight = GTK_TOGGLE_BUTTON(builder.get("btnRightLayout"));

    this->linkTypeChooser = GTK_DROP_DOWN(builder.get("cbLinkPrefix"));
    this->urlPrefixChanged(this->linkTypeChooser);

    g_signal_connect(G_OBJECT(okButton), "clicked", xoj::util::wrap_for_g_callback_v<okButtonClicked>, this);
    g_signal_connect(G_OBJECT(cancelButton), "clicked", xoj::util::wrap_for_g_callback_v<cancelButtonClicked>, this);

    g_signal_connect(G_OBJECT(layoutLeft), "clicked", xoj::util::wrap_for_g_callback_v<layoutToggledLeft>, this);
    g_signal_connect(G_OBJECT(layoutCenter), "clicked", xoj::util::wrap_for_g_callback_v<layoutToggledCenter>, this);
    g_signal_connect(G_OBJECT(layoutRight), "clicked", xoj::util::wrap_for_g_callback_v<layoutToggledRight>, this);

    g_signal_connect(G_OBJECT(linkTypeChooser), "notify::selected", G_CALLBACK(urlPrefixChangedClb), this);
}

LinkDialog::~LinkDialog() { this->callbackCancel(); };

void LinkDialog::preset(XojFont font, std::string text, std::string url, TextAlignment layout) {
    GtkTextBuffer* textBuffer = gtk_text_view_get_buffer(this->textInput);
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(textBuffer, &start, &end);
    gtk_text_buffer_insert(textBuffer, &start, text.c_str(), static_cast<int>(text.length()));
    gtk_text_view_set_buffer(this->textInput, textBuffer);
    URLPrefix prefix = this->identifyAndShortenURL(url);
    gtk_editable_set_text(GTK_EDITABLE(this->urlInput), url.c_str());
    gtk_drop_down_set_selected(this->linkTypeChooser, prefixToIndex(prefix));
    std::string fontName = font.getName() + " " + std::to_string(font.getSize());
    PangoFontDescription* fontDesc = pango_font_description_from_string(fontName.c_str());
    gtk_font_dialog_button_set_font_desc(this->fontButton, fontDesc);
    pango_font_description_free(fontDesc);
    this->layoutToggled(layout);
}

std::string LinkDialog::getText() { return this->linkText; }

std::string LinkDialog::getURL() {
    auto* selectedObj = GTK_STRING_OBJECT(gtk_drop_down_get_selected_item(this->linkTypeChooser));
    std::string res = selectedObj ? gtk_string_object_get_string(selectedObj) : "";
    if (res == "<custom>") {
        res = "";
    }
    res = res + this->linkURL;
    return res;
}

void LinkDialog::okButtonPressed() {
    GtkTextBuffer* text = gtk_text_view_get_buffer(this->textInput);
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(text, &start, &end);
    auto ownedText = xoj::util::OwnedCString::assumeOwnership(gtk_text_buffer_get_text(text, &start, &end, TRUE));
    this->linkText = std::string(ownedText.get());
    if (!this->isTextValid(this->linkText)) {
        this->linkText = "Link";
    }

    this->linkURL = std::string(gtk_editable_get_text(GTK_EDITABLE(this->urlInput)));
    if (!this->isUrlValid(this->linkURL)) {
        this->linkURL = PLACEHOLDER_HTTPS;
    }
    this->callbackOK(this);
    gtk_window_close(this->linkDialog.get());
}

void LinkDialog::cancelButtonPressed() { gtk_window_close(this->linkDialog.get()); }

bool LinkDialog::isTextValid(const std::string& text) {
    return !std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isblank(c); });
}

bool LinkDialog::isUrlValid(const std::string& url) { return !url.empty(); }

void LinkDialog::layoutToggled(TextAlignment layout) {
    this->layout = layout;
    gtk_toggle_button_set_active(this->layoutLeft, layout == TextAlignment::LEFT);
    gtk_toggle_button_set_active(this->layoutCenter, layout == TextAlignment::CENTER);
    gtk_toggle_button_set_active(this->layoutRight, layout == TextAlignment::RIGHT);
}

TextAlignment LinkDialog::getLayout() { return this->layout; }

XojFont LinkDialog::getFont() {
    if (const PangoFontDescription* fontDesc = gtk_font_dialog_button_get_font_desc(this->fontButton)) {
        auto font = xoj::util::OwnedCString::assumeOwnership(pango_font_description_to_string(fontDesc));
        return XojFont(font.get());
    }
    return XojFont();
}

void LinkDialog::urlPrefixChanged(GtkDropDown* eventSource) {
    URLPrefix prefix = indexToPrefix(gtk_drop_down_get_selected(eventSource));
    switch (prefix) {
        case URLPrefix::NONE:
            gtk_entry_set_placeholder_text(this->urlInput, PLACEHOLDER_OTHER);
            break;
        case URLPrefix::HTTP:
        case URLPrefix::HTTPS:
            gtk_entry_set_placeholder_text(this->urlInput, PLACEHOLDER_HTTPS);
            break;
        case URLPrefix::MAILTO:
            gtk_entry_set_placeholder_text(this->urlInput, PLACEHOLDER_MAIL);
            break;
        case URLPrefix::FILE:
            gtk_entry_set_placeholder_text(this->urlInput, PLACEHOLDER_FILE);
            break;
        default:
            break;
    }
}

URLPrefix LinkDialog::identifyAndShortenURL(std::string& url) {
    if (url.rfind("https://", 0) == 0) {
        url = url.substr(8);
        return URLPrefix::HTTPS;
    } else if (url.rfind("http://", 0) == 0) {
        url = url.substr(7);
        return URLPrefix::HTTP;
    } else if (url.rfind("mailto:", 0) == 0) {
        url = url.substr(7);
        return URLPrefix::MAILTO;
    } else if (url.rfind("file://", 0) == 0) {
        url = url.substr(7);
        return URLPrefix::FILE;
    } else {
        return URLPrefix::NONE;
    }
}
