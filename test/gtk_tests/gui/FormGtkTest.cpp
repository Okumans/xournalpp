/*
 * Xournal++
 *
 * A form of fields: what it shows below a field, when it asks a field and what it counts as changed
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>
#include <vector>

#include <adwaita.h>
#include <gtest/gtest.h>

#include "../control/ToolFixture.h"
#include "../plugin/FormDriver.h"
#include "gui/form/BarControl.h"
#include "gui/form/Field.h"
#include "gui/form/FieldRow.h"
#include "gui/form/Form.h"
#include "util/Json.h"

#include "WaitFor.h"

#ifdef ENABLE_PLUGINS

using xoj::form::Field;
using xoj::form::FieldRow;
using xoj::form::Form;
using xoj::form::FormField;
namespace json = xoj::json;

namespace {

json::Object options(std::initializer_list<std::pair<const char*, json::Value>> given) {
    json::Object object;
    for (const auto& [name, value]: given) {
        object.push_back({name, value});
    }
    return object;
}

std::shared_ptr<const Field> textField(const char* id, const char* label, bool required = false) {
    return xoj::form::readField(options({{"kind", {std::string("text")}},
                                         {"id", {std::string(id)}},
                                         {"label", {std::string(label)}},
                                         {"required", {required}}}));
}

/// A row which refuses what the user chooses in it, as a file which cannot be read does
class RefusingRow final: public FieldRow {
public:
    RefusingRow(): FieldRow(adw_action_row_new()) {
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(getWidget()), "Picture");
    }
    void reject() { refuse("Not a picture"); }
    void accept() { onChanged(); }

private:
    void display(const json::Value&) override {}
    json::Value read() const override { return {std::string("kept")}; }
};

class RefusingField final: public Field {
public:
    explicit RefusingField(RefusingRow** made): made(made) {}
    std::optional<json::Value> accept(const json::Value& value) const override { return value; }
    std::string describeValues() const override { return "anything"; }
    std::unique_ptr<FieldRow> makeRow() const override {
        auto row = std::make_unique<RefusingRow>();
        *made = row.get();
        return row;
    }
    std::unique_ptr<FieldRow> makeCompact() const override { return makeRow(); }
    std::unique_ptr<xoj::form::BarControl> makeBarControl(xoj::form::BarHost&) const override { return nullptr; }

private:
    RefusingRow** made;
};

class FormGtk: public ::testing::Test {
protected:
    static void SetUpTestSuite() { adw_init(); }
    void show(std::vector<FormField> fields, const json::Object& values = {}) {
        form = std::make_unique<Form>(std::move(fields), values);
        window = GTK_WINDOW(gtk_window_new());
        GtkWidget* group = adw_preferences_group_new();
        form->addTo(ADW_PREFERENCES_GROUP(group));
        form->setListener({[this]() { ++submitted; }, [this]() { ++layouts; }});
        gtk_window_set_child(window, group);
        gtk_window_present(window);
        ToolFixture::pump();
        driver = std::make_unique<FormDriver>(GTK_WIDGET(window));
    }
    void TearDown() override {
        driver.reset();
        form.reset();
        if (window) {
            gtk_window_destroy(window);
        }
        ToolFixture::pump();
    }
    /// The row is left for another one, so that what waits for that happens
    void leaveFor(const char* other) {
        gtk_widget_grab_focus(driver->row(other));
        ToolFixture::pump();
    }

    std::unique_ptr<Form> form;
    std::unique_ptr<FormDriver> driver;
    GtkWindow* window = nullptr;
    int submitted = 0;
    int layouts = 0;
};

TEST_F(FormGtk, aMessageBeginsWithAValidationAndGoesWithTheChangeWhichMakesItRight) {
    show({{textField("name", "Name", true)}});
    EXPECT_EQ(driver->message("Name"), "");
    EXPECT_EQ(layouts, 0);
    EXPECT_FALSE(form->validate());
    EXPECT_EQ(driver->message("Name"), "Enter something here");
    EXPECT_EQ(layouts, 1);
    driver->type("Name", "a");
    EXPECT_EQ(driver->message("Name"), "");
    EXPECT_EQ(layouts, 2);
    int at = 1;  // Appended: gtk_editable_set_text() empties first, which is a change of its own
    gtk_editable_insert_text(GTK_EDITABLE(driver->row("Name")), "b", 1, &at);
    ToolFixture::pump();
    EXPECT_EQ(layouts, 2) << "nothing came or went";
    driver->type("Name", "");
    EXPECT_EQ(driver->message("Name"), "Enter something here") << "refused once: asked with every change";
}

TEST_F(FormGtk, aFieldIsAskedWithDelayWhenTheUserLeavesWhatWasChanged) {
    show({{textField("name", "Name", true)}, {textField("other", "Other")}});
    leaveFor("Name");
    leaveFor("Other");
    xoj::test::runMainLoop(400);
    EXPECT_EQ(driver->message("Name"), "") << "not changed";
    driver->type("Name", "x");
    driver->type("Name", "");
    leaveFor("Name");
    leaveFor("Other");
    EXPECT_EQ(driver->message("Name"), "") << "not at once";
    EXPECT_TRUE(xoj::test::waitFor([&]() { return !driver->message("Name").empty(); }));
}

TEST_F(FormGtk, checkGetsTheValueAndAllValues) {
    std::vector<std::string> asked;
    FormField field{textField("to", "To"), [&](const json::Value& value, const json::Object& values) {
                        asked.push_back(json::write(value).value_or("") + " " + json::write({values}).value_or(""));
                        return std::string("No");
                    }};
    show({{textField("from", "From")}, field});
    driver->type("To", "9");
    EXPECT_TRUE(asked.empty()) << "not while the user types";
    EXPECT_FALSE(form->validate());
    ASSERT_EQ(asked.size(), 1U);
    EXPECT_EQ(asked[0], "\"9\" {\"from\":\"\",\"to\":\"9\"}");
    EXPECT_EQ(driver->message("To"), "No");
    driver->type("From", "1");
    EXPECT_EQ(asked.size(), 2U) << "another field may be why this one is refused";
}

TEST_F(FormGtk, validateGoesToTheFirstRefusedField) {
    show({{textField("a", "A")}, {textField("b", "B", true)}, {textField("c", "C", true)}});
    leaveFor("A");
    EXPECT_FALSE(form->validate());
    EXPECT_TRUE(driver->hasFocus("B"));
    EXPECT_NE(driver->message("B"), "");
    EXPECT_NE(driver->message("C"), "");
    EXPECT_EQ(driver->message("A"), "");
}

TEST_F(FormGtk, aRowWhichRefusesSaysSoAtOnceAndKeepsItsValue) {
    RefusingRow* row = nullptr;
    show({{std::make_shared<const RefusingField>(&row)}});
    row->reject();
    EXPECT_EQ(driver->message("Picture"), "Not a picture");
    EXPECT_TRUE(form->takeChanges().empty()) << "the value is the old one";
    row->accept();
    EXPECT_EQ(driver->message("Picture"), "");
    EXPECT_EQ(form->takeChanges().size(), 1U);
}

TEST_F(FormGtk, onlyWhatTheUserChangedIsTaken) {
    show({{textField("a", "A")}, {textField("b", "B", true)}}, options({{"a", {std::string("stored")}}}));
    EXPECT_EQ(driver->text("A"), "stored");
    EXPECT_TRUE(form->takeChanges().empty());
    driver->type("B", "x");
    driver->type("B", "");
    const auto changes = form->takeChanges();
    ASSERT_EQ(changes.size(), 1U);
    EXPECT_EQ(changes[0].field.getId(), "b");
    EXPECT_EQ(changes[0].refusal, "Enter something here");
    EXPECT_TRUE(form->takeChanges().empty()) << "once";
}

TEST_F(FormGtk, aStoredValueIsShownUnlessTheUserChangedTheField) {
    show({{textField("a", "A")}, {textField("b", "B")}});
    driver->type("B", "mine");
    const json::Value one{std::string("one")};
    form->showStored("a", &one);
    form->showStored("b", &one);
    EXPECT_EQ(driver->text("A"), "one");
    EXPECT_EQ(driver->text("B"), "mine");
    EXPECT_EQ(form->takeChanges().size(), 1U) << "showing is no change";
    form->showStored("b", &one);
    EXPECT_EQ(driver->text("B"), "one") << "taken: the field is free again";
}

TEST_F(FormGtk, enterInATextSubmits) {
    show({{textField("a", "A")}});
    driver->enter("A");
    EXPECT_EQ(submitted, 1);
}

}  // namespace

#endif
