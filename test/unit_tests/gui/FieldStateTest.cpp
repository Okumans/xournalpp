/*
 * Xournal++
 *
 * What a field of a panel keeps, and what each event makes of it
 *
 * @license GNU GPLv2 or later
 */

#include <string>

#include <gtest/gtest.h>

#include "gui/blocks/BlockContents.h"
#include "gui/form/Field.h"

namespace json = xoj::json;
using xoj::blocks::FieldState;

namespace {

json::Value text(const char* value) { return {std::string(value)}; }

std::shared_ptr<const xoj::form::Field> numberUpTo(int most) {
    json::Object options;
    options.push_back({"kind", {std::string("number")}});
    options.push_back({"id", {std::string("n")}});
    options.push_back({"label", {std::string("N")}});
    options.push_back({"max", {int64_t(most)}});
    options.push_back({"default", {int64_t(1)}});
    return xoj::form::readField(std::move(options));
}

/// A field with everything of a user: a message, a change which nobody has heard of, a refused value
void use(FieldState& state) {
    state.contentSet(*numberUpTo(100), nullptr);
    state.typed({int64_t(50)}, true, nullptr);
    state.getMemory().checked("too small", true);
    state.storeAnswered(false);
}

void expectNothingOfTheUser(FieldState& state) {
    EXPECT_FALSE(state.getMemory().isTouched());
    EXPECT_FALSE(state.getMemory().isStrict());
    EXPECT_EQ(state.getMemory().getMessage(), "");
    EXPECT_FALSE(state.hasChange());
    EXPECT_FALSE(state.isUnstored());
}

}  // namespace

TEST(FieldState, theFirstContentGivesTheDefaultOrWhatIsStored) {
    FieldState state;
    state.contentSet(*numberUpTo(100), nullptr);
    EXPECT_TRUE(xoj::form::isSame(state.getValue(), {int64_t(1)}));
    FieldState setting;
    const json::Value stored{int64_t(7)};
    setting.contentSet(*numberUpTo(100), &stored);
    EXPECT_TRUE(xoj::form::isSame(setting.getValue(), stored));
}

TEST(FieldState, whatTheUserTypedStaysWhenTheContentIsSetAgain) {
    FieldState state;
    state.contentSet(*numberUpTo(100), nullptr);
    state.typed({int64_t(50)}, true, nullptr);
    const unsigned revision = state.getRevision();
    state.contentSet(*numberUpTo(100), nullptr);
    EXPECT_TRUE(xoj::form::isSame(state.getValue(), {int64_t(50)}));
    EXPECT_EQ(state.getRevision(), revision);
    EXPECT_TRUE(state.getMemory().isTouched());
    EXPECT_TRUE(state.hasChange());
}

TEST(FieldState, aValueWhichTheNewOptionsDoNotTakeIsAValueFromElsewhere) {
    FieldState state;
    use(state);
    const unsigned revision = state.getRevision();
    state.contentSet(*numberUpTo(10), nullptr);
    EXPECT_TRUE(xoj::form::isSame(state.getValue(), {int64_t(10)}));
    EXPECT_GT(state.getRevision(), revision);
    expectNothingOfTheUser(state);
}

TEST(FieldState, whatTheScriptSetsHasNothingOfTheUser) {
    FieldState state;
    use(state);
    const unsigned revision = state.getRevision();
    state.setByScript({int64_t(50)});
    EXPECT_GT(state.getRevision(), revision) << "also the same value goes over what is typed";
    expectNothingOfTheUser(state);
}

TEST(FieldState, aRefusedSettingGivesWayToWhatIsStoredElsewhere) {
    FieldState state;
    use(state);
    EXPECT_TRUE(state.settingChanged({int64_t(3)}));
    EXPECT_TRUE(xoj::form::isSame(state.getValue(), {int64_t(3)}));
    expectNothingOfTheUser(state);
}

TEST(FieldState, whatTheUserTypesStaysWhenTheSettingChangesElsewhere) {
    FieldState state;
    use(state);
    EXPECT_FALSE(state.settingChanged({int64_t(3)}, true));
    EXPECT_TRUE(xoj::form::isSame(state.getValue(), {int64_t(50)}));
    EXPECT_TRUE(state.isHeldBack());
    state.release();
    EXPECT_FALSE(state.settingChanged({int64_t(3)})) << "the setting has not changed since";
    EXPECT_TRUE(xoj::form::isSame(state.getValue(), {int64_t(50)}));
}

TEST(FieldState, aRefusedSettingStaysWhileTheSettingStaysAsItWas) {
    FieldState state;
    const json::Value stored{int64_t(7)};
    state.contentSet(*numberUpTo(100), &stored);
    state.typed({int64_t(50)}, false, nullptr);
    state.storeAnswered(false);
    EXPECT_FALSE(state.settingChanged(stored));
    EXPECT_TRUE(xoj::form::isSame(state.getValue(), {int64_t(50)}));
}

TEST(FieldState, whatTheSettingCannotKeepIsSaid) {
    FieldState state;
    use(state);
    state.getMemory().reset();
    state.storeAnswered(false, "It is too large to be stored");
    EXPECT_EQ(state.getMemory().getMessage(), "It is too large to be stored");
    state.storeAnswered(true);
    EXPECT_EQ(state.getMemory().getMessage(), "");
}

TEST(FieldState, theFailuresOfAChangeStartAgainWithNewContentAndANewValue) {
    FieldState state;
    state.contentSet(*numberUpTo(100), nullptr);
    for (int i = 0; i < 3; ++i) {
        state.typed({int64_t(i)}, true, nullptr);
        state.takeChange();
        state.changeAnswered(false);
    }
    state.typed({int64_t(9)}, true, nullptr);
    EXPECT_FALSE(state.takeChange()) << "without new content the user alone does not start it again";
    state.contentSet(*numberUpTo(100), nullptr);
    EXPECT_EQ(state.countFailures(), 3) << "content alone does not either: a change may set it";
    state.typed({int64_t(8)}, true, nullptr);
    EXPECT_TRUE(state.takeChange());
}

TEST(FieldState, aChangeIsTakenOnce) {
    FieldState state;
    use(state);
    EXPECT_TRUE(state.takeChange());
    EXPECT_FALSE(state.takeChange());
}

TEST(FieldState, changeIsNotCalledAfterThreeFailuresInARow) {
    FieldState state;
    state.contentSet(*numberUpTo(100), nullptr);
    for (int i = 0; i < 3; ++i) {
        state.typed({int64_t(i)}, true, nullptr);
        ASSERT_TRUE(state.takeChange()) << i;
        EXPECT_EQ(state.countFailures(), i);
        state.changeAnswered(false);
    }
    state.typed({int64_t(9)}, true, nullptr);
    EXPECT_FALSE(state.takeChange());
}

TEST(FieldState, aSuccessForgetsTheFailures) {
    FieldState state;
    state.contentSet(*numberUpTo(100), nullptr);
    state.changeAnswered(false);
    state.changeAnswered(true);
    EXPECT_EQ(state.countFailures(), 0);
}

TEST(FieldState, r2_aRefusedSettingWhichNewOptionsChangeShowsWhatIsStored) {
    FieldState state;
    const json::Value stored{int64_t(1)};
    state.contentSet(*numberUpTo(100), &stored);
    state.typed({int64_t(50)}, false, nullptr);
    state.storeAnswered(false);
    state.contentSet(*numberUpTo(10), &stored);
    EXPECT_TRUE(state.isUnstored() || xoj::form::isSame(state.getValue(), stored))
            << "10 is shown as stored, and 1 is";
}
