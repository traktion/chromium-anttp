// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Checks that omnibox input opens as a host by default (via the anttp policy
// provider turning the default search provider off), and that search comes
// back when the anttp defaults are turned off.

#include <string>

#include "base/command_line.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/search_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/anttp/common/anttp_constants.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_navigation_observer.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace anttp {
namespace {

// An Autonomi address: a single 64-character hex label.
constexpr char kAutonomiHost[] =
    "15df7d1b8a4fa0a5f0f2e4cd65ea4a8f1e7d3bdf3e0b4a1c2f5e6d7c8b9a0902";

class AnttpOmniboxBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    // Keep requests away from any AntTP running on the default port. Port 9
    // (discard) is closed, so navigations fail at the proxy, but they still
    // commit an error page at the anttp:// URL.
    command_line->AppendSwitchASCII("proxy-server", "127.0.0.1:9");
  }

  TemplateURLService* template_url_service() {
    TemplateURLService* service =
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
    search_test_utils::WaitForTemplateURLServiceToLoad(service);
    return service;
  }

  OmniboxEditModel* omnibox_model() {
    return BrowserWindow::FromBrowser(browser())
        ->GetLocationBar()
        ->GetOmniboxController()
        ->edit_model();
  }

  // Types `input` into the omnibox, presses Enter and returns the URL the
  // navigation finished at.
  GURL SubmitAndWait(const std::string& input) {
    content::TestNavigationObserver observer(
        browser()->GetTabStripModel()->GetActiveWebContents(), 1);
    chrome::FocusLocationBar(browser());
    ui_test_utils::SendToOmniboxAndSubmit(browser(), input);
    observer.Wait();
    return observer.last_navigation_url();
  }
};

IN_PROC_BROWSER_TEST_F(AnttpOmniboxBrowserTest, DefaultSearchIsOff) {
  EXPECT_FALSE(template_url_service()->GetDefaultSearchProvider());
}

IN_PROC_BROWSER_TEST_F(AnttpOmniboxBrowserTest, WordOpensAsHost) {
  ASSERT_FALSE(template_url_service()->GetDefaultSearchProvider());
  EXPECT_EQ(GURL("anttp://example/"), SubmitAndWait("example"));
  EXPECT_FALSE(
      AutocompleteMatch::IsSearchType(omnibox_model()->CurrentMatch().type));
}

IN_PROC_BROWSER_TEST_F(AnttpOmniboxBrowserTest, AutonomiAddressOpensAsHost) {
  ASSERT_FALSE(template_url_service()->GetDefaultSearchProvider());
  const std::string host = kAutonomiHost;
  EXPECT_EQ(GURL("anttp://" + host + "/index.html"),
            SubmitAndWait(host + "/index.html"));
}

// A search engine the user picks in Settings outranks anttp's recommended
// policy.
IN_PROC_BROWSER_TEST_F(AnttpOmniboxBrowserTest, UserChoiceTurnsSearchBackOn) {
  TemplateURLService* service = template_url_service();
  ASSERT_FALSE(service->GetDefaultSearchProvider());

  TemplateURL* engine = nullptr;
  for (TemplateURL* candidate : service->GetTemplateURLs()) {
    if (service->CanMakeDefault(candidate)) {
      engine = candidate;
      break;
    }
  }
  ASSERT_TRUE(engine);
  service->SetUserSelectedDefaultSearchProvider(engine);
  EXPECT_EQ(engine, service->GetDefaultSearchProvider());
}

class AnttpOmniboxSearchEnabledBrowserTest
    : public AnttpOmniboxBrowserTest,
      public testing::WithParamInterface<const char*> {
 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    AnttpOmniboxBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(GetParam());
  }
};

IN_PROC_BROWSER_TEST_P(AnttpOmniboxSearchEnabledBrowserTest, WordIsSearched) {
  TemplateURLService* service = template_url_service();
  ASSERT_TRUE(service->GetDefaultSearchProvider());
  // Check where the tab went rather than the omnibox's current match, which
  // resets to the committed URL once the navigation finishes.
  const GURL url = SubmitAndWait("example");
  EXPECT_TRUE(service->IsSearchResultsPageFromDefaultSearchProvider(url))
      << url;
}

INSTANTIATE_TEST_SUITE_P(All,
                         AnttpOmniboxSearchEnabledBrowserTest,
                         testing::Values(kDisableAnttpDefaultsSwitch,
                                         kEnableAnttpSearchSwitch));

}  // namespace
}  // namespace anttp
