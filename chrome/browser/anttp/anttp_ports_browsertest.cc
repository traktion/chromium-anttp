// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Checks that a port in an anttp:// URL, a typed http:// URL or a redirect
// target never reaches the AntTP proxy, and that redirects to AntTP's own
// pages on loopback http:// keep their URL.

#include <memory>
#include <string>
#include <vector>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace anttp {
namespace {

class AnttpPortsBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUp() override {
    // Stands in for AntTP. The proxy address goes on the command line, so the
    // server has to be listening before the browser starts.
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        &AnttpPortsBrowserTest::HandleRequest, base::Unretained(this)));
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

  // What the proxy was asked for, as "host/path" (the Host header plus the
  // path), in order.
  std::vector<std::string> requests() {
    base::AutoLock lock(lock_);
    return requests_;
  }

 private:
  // Runs on the server's thread. /port-redirect and /loopback-redirect answer
  // with a redirect; everything else gets a small page.
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) {
    // Skip tunnels from background traffic, such as the spellcheck
    // dictionary download (see README.md, "Known limitations").
    if (request.method == net::test_server::METHOD_CONNECT) {
      return nullptr;
    }
    auto host = request.headers.find("Host");
    {
      base::AutoLock lock(lock_);
      requests_.push_back((host == request.headers.end() ? "" : host->second) +
                          request.relative_url);
    }

    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    if (request.relative_url == "/port-redirect") {
      response->set_code(net::HTTP_FOUND);
      response->AddCustomHeader("Location", "https://example:444/landing");
    } else if (request.relative_url == "/loopback-redirect") {
      response->set_code(net::HTTP_FOUND);
      response->AddCustomHeader("Location",
                                "http://localhost:18888/swagger-ui/");
    } else {
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->set_content("<html><body>AntTP</body></html>");
    }
    return response;
  }

  base::Lock lock_;
  std::vector<std::string> requests_ GUARDED_BY(lock_);
};

IN_PROC_BROWSER_TEST_F(AnttpPortsBrowserTest, AnttpPortIsDropped) {
  EXPECT_TRUE(content::NavigateToURL(
      web_contents(), GURL("anttp://user:pass@example:8080/index.html"),
      GURL("anttp://example/index.html")));
  EXPECT_EQ(std::vector<std::string>{"example/index.html"}, requests());
}

// A typed or linked http(s):// URL is moved to anttp:// without its port.
IN_PROC_BROWSER_TEST_F(AnttpPortsBrowserTest, HttpPortIsDropped) {
  EXPECT_TRUE(content::NavigateToURL(web_contents(),
                                     GURL("http://example:8080/index.html"),
                                     GURL("anttp://example/index.html")));
  EXPECT_EQ(std::vector<std::string>{"example/index.html"}, requests());
}

IN_PROC_BROWSER_TEST_F(AnttpPortsBrowserTest, RedirectPortIsDropped) {
  EXPECT_TRUE(content::NavigateToURL(web_contents(),
                                     GURL("anttp://example/port-redirect"),
                                     GURL("anttp://example/landing")));
  EXPECT_EQ(
      (std::vector<std::string>{"example/port-redirect", "example/landing"}),
      requests());
}

// AntTP's own pages stay on http://, port included, and still go through the
// proxy.
IN_PROC_BROWSER_TEST_F(AnttpPortsBrowserTest, LoopbackRedirectKeepsUrl) {
  EXPECT_TRUE(content::NavigateToURL(
      web_contents(), GURL("anttp://example/loopback-redirect"),
      GURL("http://localhost:18888/swagger-ui/")));
  EXPECT_EQ((std::vector<std::string>{"example/loopback-redirect",
                                      "localhost:18888/swagger-ui/"}),
            requests());
}

}  // namespace
}  // namespace anttp
