// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Checks that anttp:// pages, and AntTP's own pages on http://localhost,
// loaded through a loopback AntTP proxy are shown as secure, and that error
// pages are not.

#include <memory>
#include <tuple>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "chrome/browser/ssl/chrome_security_state_util.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/security_state/core/security_state.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace anttp {
namespace {

constexpr char kAnttpUrl[] = "anttp://example/index.html";

// Stands in for AntTP: answers every proxied request with a small page.
std::unique_ptr<net::test_server::HttpResponse> ServePage(
    const net::test_server::HttpRequest& request) {
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content_type("text/html");
  response->set_content("<html><body>AntTP</body></html>");
  return response;
}

class AnttpSecurityStateBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUp() override {
    // The proxy address goes on the command line, so the server has to be
    // listening before the browser starts.
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&ServePage));
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());
    InProcessBrowserTest::SetUp();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitchASCII(
        "proxy-server", embedded_test_server()->host_port_pair().ToString());
    // anttp's default when it picks the proxy itself: send loopback hosts
    // through the proxy too.
    command_line->AppendSwitchASCII("proxy-bypass-list", "<-loopback>");
  }

  void SetUpOnMainThread() override {
    embedded_test_server()->StartAcceptingConnections();
  }

  content::WebContents* web_contents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }
};

IN_PROC_BROWSER_TEST_F(AnttpSecurityStateBrowserTest, LoopbackProxyIsSecure) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL(kAnttpUrl)));

  auto state = chrome_security_state::GetVisibleSecurityState(web_contents());
  EXPECT_EQ(GURL(kAnttpUrl), state->url);
  EXPECT_FALSE(state->is_error_page);
  EXPECT_TRUE(state->is_secure_via_trusted_transport);
  EXPECT_EQ(security_state::SECURE,
            chrome_security_state::GetSecurityLevel(web_contents()));
}

// AntTP's own pages stay on http:// on loopback hosts (see
// ShouldRedirectToAnttp()) and still go through the proxy.
IN_PROC_BROWSER_TEST_F(AnttpSecurityStateBrowserTest, LoopbackHttpIsSecure) {
  const GURL url("http://localhost/swagger-ui/index.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  auto state = chrome_security_state::GetVisibleSecurityState(web_contents());
  EXPECT_EQ(url, state->url);
  EXPECT_FALSE(state->is_error_page);
  EXPECT_TRUE(state->is_secure_via_trusted_transport);
  EXPECT_EQ(security_state::SECURE,
            chrome_security_state::GetSecurityLevel(web_contents()));
}

// Port 9 (discard) is closed, so the navigation fails at the proxy and
// commits an error page at the anttp:// URL.
class AnttpSecurityStateErrorBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitchASCII("proxy-server", "127.0.0.1:9");
  }
};

IN_PROC_BROWSER_TEST_F(AnttpSecurityStateErrorBrowserTest,
                       ErrorPageIsNotSecure) {
  content::WebContents* contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  std::ignore = ui_test_utils::NavigateToURL(browser(), GURL(kAnttpUrl));

  auto state = chrome_security_state::GetVisibleSecurityState(contents);
  EXPECT_TRUE(state->is_error_page);
  EXPECT_NE(security_state::SECURE,
            chrome_security_state::GetSecurityLevel(contents));
}

}  // namespace
}  // namespace anttp
