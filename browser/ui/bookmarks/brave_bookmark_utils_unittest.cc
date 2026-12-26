// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#include <cstddef>
#include <utility>

#include "base/functional/callback.h"
#include "brave/browser/ui/bookmark/brave_bookmark_prefs.h"
#include "chrome/browser/ui/bookmarks/bookmark_utils.h"
#include "chrome/browser/ui/bookmarks/bookmark_utils_desktop.h"
#include "chrome/browser/ui/bookmarks/test_bookmark_navigation_wrapper.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/test/base/testing_profile.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/test/test_bookmark_client.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "url/gurl.h"

namespace chrome {

TEST(BraveBookmarkUtilsTest, ChromeUISchemeIsDisplayedAsBrave) {
  EXPECT_EQ(u"brave://settings",
            FormatBookmarkURLForDisplay(GURL("chrome://settings/")));

  // Only the scheme changes; path and query are preserved.
  EXPECT_EQ(u"brave://settings/clearBrowserData?foo=bar",
            FormatBookmarkURLForDisplay(
                GURL("chrome://settings/clearBrowserData?foo=bar")));
}

TEST(BraveBookmarkUtilsTest, BraveUISchemeIsDisplayedUnchanged) {
  EXPECT_EQ(u"brave://settings",
            FormatBookmarkURLForDisplay(GURL("brave://settings/")));
}

TEST(BraveBookmarkUtilsTest, OtherSchemesAreNotRebranded) {
  EXPECT_EQ(u"https://example.com",
            FormatBookmarkURLForDisplay(GURL("https://example.com/")));

  // "chrome-extension" must not be mistaken for a "chrome" scheme match.
  EXPECT_EQ(u"chrome-extension://abcdefghijklmnop/page.html",
            FormatBookmarkURLForDisplay(
                GURL("chrome-extension://abcdefghijklmnop/page.html")));
}

}  // namespace chrome

namespace {

class PromptCapturingNavigationWrapper
    : public TestingBookmarkNavigationWrapper {
 public:
  void PromptForOpenAll(BrowserWindowInterface*,
                        size_t child_count,
                        base::OnceCallback<void(bool)> callback) override {
    prompt_child_count_ = child_count;
    prompt_callback_ = std::move(callback);
  }

  bool has_pending_prompt() const { return !prompt_callback_.is_null(); }
  size_t prompt_child_count() const { return prompt_child_count_; }
  void ResolvePrompt(bool confirmed) {
    std::move(prompt_callback_).Run(confirmed);
  }

 private:
  size_t prompt_child_count_ = 0;
  base::OnceCallback<void(bool)> prompt_callback_;
};

class BraveBookmarkOpenConfirmationTest : public testing::Test {
 public:
  void SetUp() override {
    ON_CALL(browser_, GetProfile()).WillByDefault(testing::Return(&profile_));
    bookmarks::BookmarkNavigationWrapper::SetInstanceForTesting(&navigation_);
  }

  void TearDown() override {
    bookmarks::BookmarkNavigationWrapper::SetInstanceForTesting(nullptr);
  }

 protected:
  TestingProfile* profile() { return &profile_; }
  BrowserWindowInterface* browser() { return &browser_; }

  void OpenFolder(size_t count, BrowserWindowInterface* target_browser) {
    auto model = bookmarks::TestBookmarkClient::CreateModel();
    const auto* folder =
        model->AddFolder(model->bookmark_bar_node(), 0, u"Folder");
    for (size_t i = 0; i < count; ++i) {
      model->AddURL(folder, i, u"Bookmark", GURL("https://example.com/"));
    }
    bookmarks::OpenAllIfAllowed(
        target_browser, {folder},
        ui::mojom::WindowOpenDisposition::kNewBackgroundTab);
  }

  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  testing::NiceMock<MockBrowserWindowInterface> browser_;
  PromptCapturingNavigationWrapper navigation_;
};

class BraveBookmarkOpenConfirmationBoundaryTest
    : public BraveBookmarkOpenConfirmationTest,
      public testing::WithParamInterface<size_t> {};

TEST_P(BraveBookmarkOpenConfirmationBoundaryTest,
       DefaultSettingPreservesChromiumThreshold) {
  EXPECT_TRUE(profile()->GetPrefs()->GetBoolean(
      brave::bookmarks::prefs::kConfirmOpenManyBookmarks));
  const size_t count = GetParam();
  OpenFolder(count, browser());
  if (count < bookmarks::kNumBookmarkUrlsBeforePrompting) {
    EXPECT_FALSE(navigation_.has_pending_prompt());
    EXPECT_EQ(count, navigation_.urls().size());
  } else {
    ASSERT_TRUE(navigation_.has_pending_prompt());
    EXPECT_EQ(count, navigation_.prompt_child_count());
    EXPECT_TRUE(navigation_.urls().empty());
    navigation_.ResolvePrompt(false);
    EXPECT_TRUE(navigation_.urls().empty());
  }
}

TEST_P(BraveBookmarkOpenConfirmationBoundaryTest, DisabledSettingOpensAllUrls) {
  profile()->GetPrefs()->SetBoolean(
      brave::bookmarks::prefs::kConfirmOpenManyBookmarks, false);
  OpenFolder(GetParam(), browser());
  EXPECT_FALSE(navigation_.has_pending_prompt());
  EXPECT_EQ(GetParam(), navigation_.urls().size());
}

INSTANTIATE_TEST_SUITE_P(
    BookmarkCounts,
    BraveBookmarkOpenConfirmationBoundaryTest,
    testing::Values(size_t{0}, size_t{14}, size_t{15}, size_t{16}));

TEST_F(BraveBookmarkOpenConfirmationTest, ConfirmationCanBeReenabled) {
  auto* prefs = profile()->GetPrefs();
  prefs->SetBoolean(brave::bookmarks::prefs::kConfirmOpenManyBookmarks, false);
  OpenFolder(16, browser());
  ASSERT_FALSE(navigation_.has_pending_prompt());
  EXPECT_EQ(16u, navigation_.urls().size());

  prefs->SetBoolean(brave::bookmarks::prefs::kConfirmOpenManyBookmarks, true);
  OpenFolder(16, browser());
  ASSERT_TRUE(navigation_.has_pending_prompt());
  navigation_.ResolvePrompt(false);
  EXPECT_EQ(16u, navigation_.urls().size());
}

TEST_F(BraveBookmarkOpenConfirmationTest, AcceptedBatchOpensAllUrls) {
  OpenFolder(16, browser());
  ASSERT_TRUE(navigation_.has_pending_prompt());
  navigation_.ResolvePrompt(true);
  EXPECT_EQ(16u, navigation_.urls().size());
}

TEST_F(BraveBookmarkOpenConfirmationTest, NullBrowserPreservesDefaultPrompt) {
  profile()->GetPrefs()->SetBoolean(
      brave::bookmarks::prefs::kConfirmOpenManyBookmarks, false);
  OpenFolder(16, nullptr);
  ASSERT_TRUE(navigation_.has_pending_prompt());
  navigation_.ResolvePrompt(false);
  EXPECT_TRUE(navigation_.urls().empty());
}

}  // namespace
