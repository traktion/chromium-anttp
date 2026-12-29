// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Checks that the browser process notices when AntTP's REST API refuses a
// request from an app, which the page only sees as a network error.

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/anttp/browser/anttp_content_browser.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace anttp {
namespace {

constexpr char kApp[] = "anttp://my-app/";

// Resolves to "response" or to the name of the error.
constexpr char kPut[] =
    "fetch('//v1.rest.api/pointer', {method: 'PUT', body: 'x'})"
    ".then(() => 'response', e => e.name)";

// Multipart, so it is sent without a preflight.
constexpr char kMultipartPost[] =
    "(() => { const form = new FormData(); form.append('file', 'x');"
    "return fetch('//v1.rest.api/multipart', {method: 'POST', body: form})"
    ".then(() => 'response', e => e.name); })()";

class AnttpWriteRefusalBrowserTest : public InProcessBrowserTest {
 protected:
  using Refusal = std::pair<url::Origin, content::GlobalRenderFrameHostId>;

  void SetUp() override {
    // Stands in for AntTP. The proxy address goes on the command line, so the
    // server has to be listening before the browser starts.
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        &AnttpWriteRefusalBrowserTest::HandleRequest, base::Unretained(this)));
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());
    InProcessBrowserTest::SetUp();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitchASCII(
        "proxy-server", embedded_test_server()->host_port_pair().ToString());
    command_line->AppendSwitchASCII("proxy-bypass-list", "<-loopback>");
  }

  void SetUpOnMainThread() override {
    embedded_test_server()->StartAcceptingConnections();
    SetApiRefusedCallbackForTesting(base::BindRepeating(
        [](std::vector<Refusal>* refusals, const url::Origin& app,
           content::GlobalRenderFrameHostId frame_id) {
          refusals->emplace_back(app, frame_id);
        },
        &refusals_));
    ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kApp)));
  }

  void TearDownOnMainThread() override { SetApiRefusedCallbackForTesting({}); }

  content::WebContents* web_contents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  void ExpectOneRefusalFromPage() {
    ASSERT_EQ(1u, refusals_.size());
    EXPECT_EQ(url::Origin::Create(GURL(kApp)), refusals_[0].first);
    EXPECT_EQ(web_contents()->GetPrimaryMainFrame()->GetGlobalId(),
              refusals_[0].second);
  }

  void set_app_is_allowed() {
    base::AutoLock lock(lock_);
    app_is_allowed_ = true;
  }

  // What was sent to other hosts than the app's, as "METHOD host/path".
  std::vector<std::string> api_requests() {
    base::AutoLock lock(lock_);
    return api_requests_;
  }

  std::vector<Refusal> refusals_;

 private:
  // Runs on the server's thread.
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) {
    // Skip tunnels from background traffic (see README.md).
    if (request.method == net::test_server::METHOD_CONNECT) {
      return nullptr;
    }
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    auto host = request.headers.find("Host");
    if (host == request.headers.end() || host->second == "my-app") {
      if (request.relative_url == "/worker.js") {
        response->set_content_type("text/javascript");
        response->set_content(
            base::StrCat({kPut, ".then(result => postMessage(result));"}));
      } else if (request.relative_url == "/nested.js") {
        response->set_content_type("text/javascript");
        response->set_content(
            "const worker = new Worker('/worker.js');"
            "worker.onmessage = e => postMessage(e.data);");
      } else {
        response->set_content_type("text/html");
        response->set_content("<html><body>App</body></html>");
      }
      return response;
    }

    base::AutoLock lock(lock_);
    api_requests_.push_back(base::StrCat(
        {request.method_string, " ", host->second, request.relative_url}));
    if (app_is_allowed_) {
      response->AddCustomHeader("Access-Control-Allow-Origin", "*");
      response->AddCustomHeader("Access-Control-Allow-Methods", "PUT");
    } else {
      // As AntTP does: no CORS headers, on a preflight or the request itself.
      response->set_code(net::HTTP_FORBIDDEN);
      response->AddCustomHeader("Cache-Control", "no-store");
      response->set_content_type("application/json");
      response->set_content("{\"error\": \"not allowed\"}");
    }
    return response;
  }

  base::Lock lock_;
  bool app_is_allowed_ GUARDED_BY(lock_) = false;
  std::vector<std::string> api_requests_ GUARDED_BY(lock_);
};

IN_PROC_BROWSER_TEST_F(AnttpWriteRefusalBrowserTest, RefusedPreflight) {
  EXPECT_EQ("TypeError", content::EvalJs(web_contents(), kPut));
  EXPECT_EQ(std::vector<std::string>{"OPTIONS v1.rest.api/pointer"},
            api_requests());
  ExpectOneRefusalFromPage();
}

IN_PROC_BROWSER_TEST_F(AnttpWriteRefusalBrowserTest, RefusedWithoutPreflight) {
  EXPECT_EQ("TypeError", content::EvalJs(web_contents(), kMultipartPost));
  EXPECT_EQ(std::vector<std::string>{"POST v1.rest.api/multipart"},
            api_requests());
  ExpectOneRefusalFromPage();
}

// A refused preflight isn't cached, so trying again works straight away.
IN_PROC_BROWSER_TEST_F(AnttpWriteRefusalBrowserTest, RetryOnceAllowed) {
  EXPECT_EQ("TypeError", content::EvalJs(web_contents(), kPut));
  set_app_is_allowed();
  EXPECT_EQ("response", content::EvalJs(web_contents(), kPut));
  EXPECT_EQ((std::vector<std::string>{"OPTIONS v1.rest.api/pointer",
                                      "OPTIONS v1.rest.api/pointer",
                                      "PUT v1.rest.api/pointer"}),
            api_requests());
  ExpectOneRefusalFromPage();
}

IN_PROC_BROWSER_TEST_F(AnttpWriteRefusalBrowserTest, OtherHostsAreIgnored) {
  EXPECT_EQ("TypeError",
            content::EvalJs(web_contents(),
                            "fetch('//other-app/', {method: 'PUT'})"
                            ".then(() => 'response', e => e.name)"));
  EXPECT_EQ(std::vector<std::string>{"OPTIONS other-app/"}, api_requests());
  EXPECT_TRUE(refusals_.empty());
}

// AntTP let this one through. It fails as the app asked for credentials, which
// permission to write wouldn't change.
IN_PROC_BROWSER_TEST_F(AnttpWriteRefusalBrowserTest, OtherErrorsAreIgnored) {
  set_app_is_allowed();
  EXPECT_EQ("TypeError",
            content::EvalJs(web_contents(),
                            "fetch('//v1.rest.api/x', {credentials: 'include'})"
                            ".then(() => 'response', e => e.name)"));
  EXPECT_EQ(std::vector<std::string>{"GET v1.rest.api/x"}, api_requests());
  EXPECT_TRUE(refusals_.empty());
}

// Two tabs of an app share a process, and both have a worker.
IN_PROC_BROWSER_TEST_F(AnttpWriteRefusalBrowserTest, WorkerInVisibleTab) {
  constexpr char kKeepWorker[] =
      "new Promise(resolve => {"
      "  window.worker = new Worker('/worker.js');"
      "  worker.onmessage = e => resolve(e.data);"
      "})";
  content::WebContents* first = web_contents();
  content::WebContentsAddedObserver added;
  ASSERT_TRUE(content::ExecJs(first, "window.open('/second') && 0"));
  content::WebContents* second = added.GetWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(second));
  ASSERT_EQ(first->GetPrimaryMainFrame()->GetProcess(),
            second->GetPrimaryMainFrame()->GetProcess());
  ASSERT_EQ("TypeError", content::EvalJs(first, kKeepWorker));
  ASSERT_EQ("TypeError", content::EvalJs(second, kKeepWorker));

  for (content::WebContents* visible : {first, second}) {
    TabStripModel* tabs = browser()->GetTabStripModel();
    tabs->ActivateTabAt(tabs->GetIndexOfWebContents(visible));
    ASSERT_EQ(content::Visibility::VISIBLE, visible->GetVisibility());
    refusals_.clear();
    ASSERT_EQ("TypeError", content::EvalJs(visible, kKeepWorker));
    ASSERT_EQ(1u, refusals_.size());
    EXPECT_EQ(visible->GetPrimaryMainFrame()->GetGlobalId(),
              refusals_[0].second);
  }
}

// A dedicated worker belongs to a page, so its refusals should lead to it.
IN_PROC_BROWSER_TEST_F(AnttpWriteRefusalBrowserTest, DedicatedWorker) {
  EXPECT_EQ("TypeError",
            content::EvalJs(web_contents(),
                            "new Promise(resolve => {"
                            "  const worker = new Worker('/worker.js');"
                            "  worker.onmessage = e => resolve(e.data);"
                            "  worker.onerror = () => resolve('no worker');"
                            "})"));
  ExpectOneRefusalFromPage();
}

IN_PROC_BROWSER_TEST_F(AnttpWriteRefusalBrowserTest, NestedDedicatedWorker) {
  EXPECT_EQ("TypeError",
            content::EvalJs(web_contents(),
                            "new Promise(resolve => {"
                            "  const worker = new Worker('/nested.js');"
                            "  worker.onmessage = e => resolve(e.data);"
                            "  worker.onerror = () => resolve('no worker');"
                            "})"));
  ExpectOneRefusalFromPage();
}

}  // namespace
}  // namespace anttp
