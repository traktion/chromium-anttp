// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Checks that the user is asked about an undecided app that tries to write,
// and that AntTP is told the answer, with stand-ins for AntTP's proxy and its
// admin API.

#include "components/anttp/browser/anttp_write_prompt.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/synchronization/lock.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "base/thread_annotations.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/window_open_disposition.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/dialog_test.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"
#include "url/gurl.h"

namespace anttp {
namespace {

using net::test_server::BasicHttpResponse;
using net::test_server::HttpRequest;
using net::test_server::HttpResponse;

constexpr char kApp[] = "anttp://my-app/";
constexpr char kOtherApp[] = "anttp://other-app/";
constexpr char kPut[] =
    "fetch('anttp://v1.rest.api/pointer', {method: 'PUT', body: 'x'})"
    ".then(() => 'response', e => e.name)";
constexpr char kGetQuery[] = "GET /apps?origin=anttp%3A%2F%2Fmy-app";

class AnttpWritePromptBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUp() override {
    ASSERT_TRUE(directory_.CreateUniqueTempDir());
    ASSERT_TRUE(base::WriteFile(token_file(), "secret"));
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        &AnttpWritePromptBrowserTest::HandleProxy, base::Unretained(this)));
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());
    admin_server_.RegisterRequestHandler(base::BindRepeating(
        &AnttpWritePromptBrowserTest::HandleAdmin, base::Unretained(this)));
    ASSERT_TRUE(admin_server_.InitializeAndListen());
    InProcessBrowserTest::SetUp();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitchASCII(
        "proxy-server", embedded_test_server()->host_port_pair().ToString());
    command_line->AppendSwitchASCII("proxy-bypass-list", "<-loopback>");
    // anttp's default, which must let the admin API through.
    command_line->AppendSwitchASCII(
        "host-resolver-rules",
        "MAP * ~NOTFOUND , EXCLUDE localhost , EXCLUDE 127.0.0.1");
    // Never the real one: AntTP may be running on this computer.
    command_line->AppendSwitchASCII("anttp-admin-port",
                                    base::NumberToString(admin_server_.port()));
    command_line->AppendSwitchPath("anttp-admin-token-file", token_file());
  }

  void SetUpOnMainThread() override {
    embedded_test_server()->StartAcceptingConnections();
    admin_server_.StartAcceptingConnections();
    ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kApp)));
  }

  base::FilePath token_file() {
    return directory_.GetPath().AppendASCII("admin-token");
  }

  content::WebContents* web_contents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  std::string Write() {
    return content::EvalJs(web_contents(), kPut).ExtractString();
  }

  // Has the app try to write, and returns the prompt that this leads to.
  views::Widget* WriteAndWaitForPrompt() {
    views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey(),
                                         kWritePromptName);
    EXPECT_EQ("TypeError", Write());
    return waiter.WaitIfNeededAndGet();
  }

  // Has the app try to write, and checks that this doesn't lead to a prompt.
  void WriteWithoutPrompt() {
    bool shown = false;
    views::AnyWidgetObserver observer{views::test::AnyWidgetTestPasskey()};
    observer.set_shown_callback(
        base::BindRepeating([](bool* shown, views::Widget*) { *shown = true; },
                            &shown));
    EXPECT_EQ("TypeError", Write());
    // Nothing says that there won't be a prompt, so give it time to appear.
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), base::Seconds(1));
    run_loop.Run();
    EXPECT_FALSE(shown);
  }

  void Dismiss(views::Widget* prompt) {
    views::test::WidgetDestroyedWaiter waiter(prompt);
    prompt->CloseWithReason(views::Widget::ClosedReason::kEscKeyPressed);
    waiter.Wait();
  }

  void WaitForAdminRequests(size_t count) {
    ASSERT_TRUE(
        base::test::RunUntil([&] { return admin_requests().size() >= count; }));
  }

  // "METHOD path body" of each accepted call to the admin API.
  std::vector<std::string> admin_requests() {
    base::AutoLock lock(lock_);
    return admin_requests_;
  }

  void set_put_fails() {
    base::AutoLock lock(lock_);
    put_fails_ = true;
  }

  net::EmbeddedTestServer admin_server_;

 private:
  // Both run on their server's thread.
  std::unique_ptr<HttpResponse> HandleProxy(const HttpRequest& request) {
    if (request.method == net::test_server::METHOD_CONNECT) {
      return nullptr;
    }
    auto response = std::make_unique<BasicHttpResponse>();
    auto host = request.headers.find("Host");
    if (host == request.headers.end() || host->second != "v1.rest.api") {
      response->set_content_type("text/html");
      response->set_content("<html><body>App</body></html>");
      return response;
    }
    base::AutoLock lock(lock_);
    if (state_ == "allowed") {
      response->AddCustomHeader("Access-Control-Allow-Origin", "*");
      response->AddCustomHeader("Access-Control-Allow-Methods", "PUT");
    } else {
      response->set_code(net::HTTP_FORBIDDEN);
    }
    return response;
  }

  std::unique_ptr<HttpResponse> HandleAdmin(const HttpRequest& request) {
    auto response = std::make_unique<BasicHttpResponse>();
    response->set_content_type("application/json");
    auto token = request.headers.find("Authorization");
    if (request.headers.contains("Origin")) {
      response->set_code(net::HTTP_FORBIDDEN);
      return response;
    }
    if (token == request.headers.end() || token->second != "Bearer secret") {
      response->set_code(net::HTTP_UNAUTHORIZED);
      return response;
    }
    if (request.GetURL().path() != "/apps") {
      response->set_code(net::HTTP_NOT_FOUND);
      response->set_content(R"({"error": "not found"})");
      return response;
    }
    base::AutoLock lock(lock_);
    admin_requests_.push_back(std::string(base::TrimWhitespaceASCII(
        base::StrCat({request.method_string, " ", request.relative_url, " ",
                      request.content}),
        base::TRIM_ALL)));
    if (request.method == net::test_server::METHOD_PUT) {
      if (put_fails_) {
        response->set_code(net::HTTP_NOT_FOUND);
        response->set_content(R"({"error": "leads nowhere"})");
        return response;
      }
      state_ = *base::JSONReader::ReadDict(request.content,
                                           base::JSON_PARSE_RFC)
                    ->FindString("write");
    }
    response->set_content(base::StrCat(
        {R"({"origin": "anttp://my-app", "write": ")", state_, "\"}"}));
    return response;
  }

  base::ScopedTempDir directory_;
  base::Lock lock_;
  std::string state_ GUARDED_BY(lock_) = "undecided";
  bool put_fails_ GUARDED_BY(lock_) = false;
  std::vector<std::string> admin_requests_ GUARDED_BY(lock_);
};

IN_PROC_BROWSER_TEST_F(AnttpWritePromptBrowserTest, AllowThenRetry) {
  views::Widget* prompt = WriteAndWaitForPrompt();
  // Enter must not choose, as the prompt can appear while the user types.
  EXPECT_EQ(static_cast<int>(ui::mojom::DialogButton::kNone),
            prompt->widget_delegate()->AsDialogDelegate()
                ->GetDefaultDialogButton());
  views::test::AcceptDialog(prompt);
  WaitForAdminRequests(2);
  EXPECT_EQ((std::vector<std::string>{
                kGetQuery,
                R"(PUT /apps {"origin":"anttp://my-app","write":"allowed"})"}),
            admin_requests());
  EXPECT_EQ("response", Write());
}

IN_PROC_BROWSER_TEST_F(AnttpWritePromptBrowserTest, AllowForLimitedTime) {
  views::Widget* prompt = WriteAndWaitForPrompt();
  views::View* extra =
      prompt->widget_delegate()->AsDialogDelegate()->GetExtraView();
  ASSERT_TRUE(extra);
  views::test::WidgetDestroyedWaiter waiter(prompt);
  // Late enough not to be taken for an accidental click.
  views::test::ButtonTestApi(static_cast<views::Button*>(extra))
      .NotifyClick(ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_SPACE,
                                ui::EF_NONE,
                                base::TimeTicks::Now() + base::Seconds(5)));
  waiter.Wait();
  WaitForAdminRequests(2);
  EXPECT_EQ(
      R"(PUT /apps {"expires_in":900,"origin":"anttp://my-app","write":"allowed"})",
      admin_requests()[1]);
  EXPECT_EQ("response", Write());
}

IN_PROC_BROWSER_TEST_F(AnttpWritePromptBrowserTest, BlockedAppDoesNotAskAgain) {
  views::test::CancelDialog(WriteAndWaitForPrompt());
  WaitForAdminRequests(2);
  EXPECT_EQ(R"(PUT /apps {"origin":"anttp://my-app","write":"blocked"})",
            admin_requests()[1]);
  WriteWithoutPrompt();
}

IN_PROC_BROWSER_TEST_F(AnttpWritePromptBrowserTest, DismissedUntilUserReloads) {
  Dismiss(WriteAndWaitForPrompt());
  WriteWithoutPrompt();

  // The page can't bring the prompt back itself.
  {
    content::TestNavigationObserver observer(web_contents());
    ASSERT_TRUE(content::ExecJs(web_contents(), "location.reload()"));
    observer.Wait();
  }
  WriteWithoutPrompt();
  // Nothing was decided, and AntTP wasn't asked again.
  EXPECT_EQ(std::vector<std::string>{kGetQuery}, admin_requests());

  {
    content::TestNavigationObserver observer(web_contents());
    web_contents()->GetController().Reload(content::ReloadType::NORMAL, false);
    observer.Wait();
  }
  Dismiss(WriteAndWaitForPrompt());
}

// The prompt closes with its page, which isn't the user's answer.
IN_PROC_BROWSER_TEST_F(AnttpWritePromptBrowserTest, UserOpensOtherApp) {
  views::Widget* prompt = WriteAndWaitForPrompt();
  views::test::WidgetDestroyedWaiter waiter(prompt);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kOtherApp)));
  waiter.Wait();
  Dismiss(WriteAndWaitForPrompt());
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kApp)));
  Dismiss(WriteAndWaitForPrompt());
}

IN_PROC_BROWSER_TEST_F(AnttpWritePromptBrowserTest, ClosingTabIsNoAnswer) {
  content::WebContents* first = web_contents();
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(kApp), WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  ASSERT_NE(first, web_contents());
  views::Widget* prompt = WriteAndWaitForPrompt();
  views::test::WidgetDestroyedWaiter waiter(prompt);
  web_contents()->Close();
  waiter.Wait();
  ASSERT_TRUE(base::test::RunUntil([&] { return web_contents() == first; }));
  Dismiss(WriteAndWaitForPrompt());
}

// Dismissing one app's prompt doesn't silence the next app in the tab.
IN_PROC_BROWSER_TEST_F(AnttpWritePromptBrowserTest, LinkToOtherApp) {
  Dismiss(WriteAndWaitForPrompt());
  ASSERT_TRUE(
      content::NavigateToURLFromRenderer(web_contents(), GURL(kOtherApp)));
  Dismiss(WriteAndWaitForPrompt());
  // The first app is still silent, as the user didn't open it.
  ASSERT_TRUE(content::NavigateToURLFromRenderer(web_contents(), GURL(kApp)));
  WriteWithoutPrompt();
}

// A page can't get another try by leaving while its prompt is open.
IN_PROC_BROWSER_TEST_F(AnttpWritePromptBrowserTest, PageClosesItsPrompt) {
  views::Widget* prompt = WriteAndWaitForPrompt();
  views::test::WidgetDestroyedWaiter waiter(prompt);
  ASSERT_TRUE(
      content::NavigateToURLFromRenderer(web_contents(), GURL(kOtherApp)));
  waiter.Wait();
  ASSERT_TRUE(content::NavigateToURLFromRenderer(web_contents(), GURL(kApp)));
  WriteWithoutPrompt();
}

IN_PROC_BROWSER_TEST_F(AnttpWritePromptBrowserTest, OnePromptForManyWrites) {
  views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey(),
                                       kWritePromptName);
  EXPECT_EQ("TypeError",
            content::EvalJs(web_contents(),
                            base::StrCat({"Promise.all([", kPut, ",", kPut, ",",
                                          kPut, "]).then(r => r[2])"})));
  views::Widget* prompt = waiter.WaitIfNeededAndGet();
  WriteWithoutPrompt();
  EXPECT_EQ(std::vector<std::string>{kGetQuery}, admin_requests());
  Dismiss(prompt);
}

IN_PROC_BROWSER_TEST_F(AnttpWritePromptBrowserTest, FailureToSaveIsShown) {
  set_put_fails();
  views::Widget* prompt = WriteAndWaitForPrompt();
  views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey(),
                                       kWriteErrorName);
  views::test::AcceptDialog(prompt);
  views::test::AcceptDialog(waiter.WaitIfNeededAndGet());
  // Still undecided, so the user can try again.
  Dismiss(WriteAndWaitForPrompt());
}

IN_PROC_BROWSER_TEST_F(AnttpWritePromptBrowserTest, WrongToken) {
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::WriteFile(token_file(), "wrong"));
  }
  WriteWithoutPrompt();
}

IN_PROC_BROWSER_TEST_F(AnttpWritePromptBrowserTest, NotRunning) {
  ASSERT_TRUE(admin_server_.ShutdownAndWaitUntilComplete());
  WriteWithoutPrompt();
}

// Every app opened by path shares this origin, so it can't be allowed for good.
IN_PROC_BROWSER_TEST_F(AnttpWritePromptBrowserTest, SharedOrigin) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(),
                                     GURL("http://localhost:18888/app/")));
  views::Widget* prompt = WriteAndWaitForPrompt();
  EXPECT_FALSE(prompt->widget_delegate()->AsDialogDelegate()->GetExtraView());
  views::test::AcceptDialog(prompt);
  WaitForAdminRequests(2);
  EXPECT_EQ(
      R"(PUT /apps {"expires_in":900,"origin":"http://localhost:18888","write":"allowed"})",
      admin_requests()[1]);
}

}  // namespace
}  // namespace anttp
