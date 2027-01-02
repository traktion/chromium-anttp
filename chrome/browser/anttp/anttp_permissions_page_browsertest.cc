// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Checks chrome://permissions against a stand-in for AntTP: that it shows and
// changes which apps may write, and that web pages can't get at it.

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/synchronization/lock.h"
#include "base/test/run_until.h"
#include "base/thread_annotations.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/anttp/browser/anttp_write_prompt.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/base/url_util.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace anttp {
namespace {

using net::test_server::BasicHttpResponse;
using net::test_server::HttpRequest;
using net::test_server::HttpResponse;

constexpr char kPage[] = "chrome://permissions/";
constexpr char kApp[] = "anttp://my-app";

class AnttpPermissionsPageBrowserTest : public InProcessBrowserTest {
 protected:
  struct Entry {
    std::string write;
    std::optional<int> expires_in;
  };

  void SetUp() override {
    ASSERT_TRUE(directory_.CreateUniqueTempDir());
    ASSERT_TRUE(base::WriteFile(token_file(), "secret-token"));
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        &AnttpPermissionsPageBrowserTest::HandleProxy, base::Unretained(this)));
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());
    admin_server_.RegisterRequestHandler(base::BindRepeating(
        &AnttpPermissionsPageBrowserTest::HandleAdmin, base::Unretained(this)));
    ASSERT_TRUE(admin_server_.InitializeAndListen());
    InProcessBrowserTest::SetUp();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitchASCII(
        "proxy-server", embedded_test_server()->host_port_pair().ToString());
    command_line->AppendSwitchASCII("proxy-bypass-list", "<-loopback>");
    // Never the real one: AntTP may be running on this computer.
    command_line->AppendSwitchASCII("anttp-admin-port",
                                    base::NumberToString(admin_server_.port()));
    command_line->AppendSwitchPath("anttp-admin-token-file", token_file());
  }

  void SetUpOnMainThread() override {
    embedded_test_server()->StartAcceptingConnections();
    admin_server_.StartAcceptingConnections();
  }

  base::FilePath token_file() {
    return directory_.GetPath().AppendASCII("admin-token");
  }

  content::WebContents* web_contents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  void SetApp(const std::string& origin, Entry entry) {
    base::AutoLock lock(lock_);
    apps_[origin] = entry;
  }

  // "write" or "write/expires_in", or "" if AntTP doesn't know the app.
  std::string GetApp(const std::string& origin) {
    base::AutoLock lock(lock_);
    auto it = apps_.find(origin);
    if (it == apps_.end()) {
      return "";
    }
    return it->second.expires_in
               ? base::StrCat({it->second.write, "/",
                               base::NumberToString(*it->second.expires_in)})
               : it->second.write;
  }

  void set_put_fails() {
    base::AutoLock lock(lock_);
    put_fails_ = true;
  }

  void OpenPage() {
    ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kPage)));
  }

  // Each app as "origin|state|button,button", one on each line.
  std::string Rows() {
    return content::EvalJs(web_contents(), R"((() => {
        const root = document.querySelector('permissions-app')?.shadowRoot;
        if (!root) {
          return '';
        }
        return [...root.querySelectorAll('#apps li')].map(row => [
          row.querySelector('.origin').textContent.trim(),
          row.querySelector('.state').textContent.trim(),
          [...row.querySelectorAll('cr-button')].filter(b => !b.hidden)
              .map(b => b.className).join(','),
        ].join('|')).join('\n');
      })())")
        .ExtractString();
  }

  // The page refreshes by itself, so what it should show can take a while.
  void WaitForRows(std::string_view expected) {
    EXPECT_TRUE(base::test::RunUntil([&] { return Rows() == expected; }))
        << Rows();
  }

  std::string Error() {
    return content::EvalJs(web_contents(), R"((() => {
        const e = document.querySelector('permissions-app')?.shadowRoot
            ?.querySelector('#error');
        return e ? e.textContent.trim() : '';
      })())")
        .ExtractString();
  }

  bool IsEmptyTextShown() {
    return content::EvalJs(web_contents(), R"((() => {
        return Boolean(document.querySelector('permissions-app')?.shadowRoot
            ?.querySelector('#empty'));
      })())")
        .ExtractBool();
  }

  void Click(std::string_view button) {
    ASSERT_TRUE(content::ExecJs(
        web_contents(),
        base::StrCat({"document.querySelector('permissions-app').shadowRoot"
                      ".querySelector('#apps li .",
                      button, "').click()"})));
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
    if (host != request.headers.end() && host->second == "v1.rest.api") {
      response->set_code(net::HTTP_FORBIDDEN);
      return response;
    }
    response->set_content_type("text/html");
    response->set_content("<html><body>App</body></html>");
    return response;
  }

  static base::DictValue ToDict(const std::string& origin, const Entry& entry) {
    base::DictValue dict;
    dict.Set("origin", origin);
    dict.Set("write", entry.write);
    if (entry.expires_in) {
      dict.Set("expires_in", *entry.expires_in);
    }
    return dict;
  }

  std::unique_ptr<HttpResponse> HandleAdmin(const HttpRequest& request) {
    auto response = std::make_unique<BasicHttpResponse>();
    response->set_content_type("application/json");
    auto token = request.headers.find("Authorization");
    if (request.headers.contains("Origin") || token == request.headers.end() ||
        token->second != "Bearer secret-token") {
      response->set_code(net::HTTP_UNAUTHORIZED);
      return response;
    }
    if (request.GetURL().path() != "/apps") {
      response->set_code(net::HTTP_NOT_FOUND);
      response->set_content(R"({"error": "not found"})");
      return response;
    }

    base::AutoLock lock(lock_);
    std::string origin;
    if (request.method == net::test_server::METHOD_PUT) {
      if (put_fails_) {
        response->set_code(net::HTTP_NOT_FOUND);
        response->set_content(R"({"error": "leads nowhere"})");
        return response;
      }
      base::DictValue body =
          *base::JSONReader::ReadDict(request.content, base::JSON_PARSE_RFC);
      origin = *body.FindString("origin");
      apps_[origin] = {*body.FindString("write"), body.FindInt("expires_in")};
    } else if (!net::GetValueForKeyInQuery(request.GetURL(), "origin",
                                           &origin)) {
      base::ListValue apps;
      for (const auto& [name, entry] : apps_) {
        apps.Append(ToDict(name, entry));
      }
      base::DictValue list;
      list.Set("apps", std::move(apps));
      response->set_content(*base::WriteJson(list));
      return response;
    } else if (request.method == net::test_server::METHOD_DELETE) {
      apps_.erase(origin);
    }
    auto it = apps_.find(origin);
    response->set_content(*base::WriteJson(
        ToDict(origin, it == apps_.end() ? Entry{"undecided"} : it->second)));
    return response;
  }

  base::ScopedTempDir directory_;
  base::Lock lock_;
  std::map<std::string, Entry> apps_ GUARDED_BY(lock_);
  bool put_fails_ GUARDED_BY(lock_) = false;
};

IN_PROC_BROWSER_TEST_F(AnttpPermissionsPageBrowserTest, ListsApps) {
  SetApp("anttp://a", {"allowed"});
  SetApp("anttp://b", {"allowed", 890});
  SetApp("anttp://c", {"blocked"});
  SetApp("anttp://localhost:4200", {"allowed", 30});
  SetApp("none", {"blocked"});
  OpenPage();
  WaitForRows(
      "anttp://a|Allowed|allow-limited,block,remove\n"
      "anttp://b|Allowed for 15 more minutes|"
      "allow,allow-limited,block,remove\n"
      "anttp://c|Blocked|allow,allow-limited,remove\n"
      // Many apps share it, so it can't be allowed for good.
      "anttp://localhost:4200|Allowed for less than a minute|"
      "allow-limited,block,remove\n"
      "Programs that send no origin (e.g. curl)|Blocked|"
      "allow,allow-limited,remove");
  EXPECT_EQ("", Error());
  EXPECT_FALSE(IsEmptyTextShown());
}

IN_PROC_BROWSER_TEST_F(AnttpPermissionsPageBrowserTest, ChangesApp) {
  SetApp(kApp, {"allowed"});
  OpenPage();
  WaitForRows("anttp://my-app|Allowed|allow-limited,block,remove");
  Click("block");
  WaitForRows("anttp://my-app|Blocked|allow,allow-limited,remove");
  EXPECT_EQ("blocked", GetApp(kApp));
  Click("allow-limited");
  WaitForRows(
      "anttp://my-app|Allowed for 15 more minutes|"
      "allow,allow-limited,block,remove");
  EXPECT_EQ("allowed/900", GetApp(kApp));
  Click("allow");
  WaitForRows("anttp://my-app|Allowed|allow-limited,block,remove");
  EXPECT_EQ("allowed", GetApp(kApp));
  Click("remove");
  WaitForRows("");
  EXPECT_EQ("", GetApp(kApp));
  EXPECT_TRUE(IsEmptyTextShown());
}

IN_PROC_BROWSER_TEST_F(AnttpPermissionsPageBrowserTest, ShowsOtherChanges) {
  OpenPage();
  EXPECT_TRUE(base::test::RunUntil([&] { return IsEmptyTextShown(); }));
  SetApp(kApp, {"blocked"});
  WaitForRows("anttp://my-app|Blocked|allow,allow-limited,remove");
}

IN_PROC_BROWSER_TEST_F(AnttpPermissionsPageBrowserTest, FailedChange) {
  SetApp(kApp, {"blocked"});
  set_put_fails();
  OpenPage();
  WaitForRows("anttp://my-app|Blocked|allow,allow-limited,remove");
  Click("allow");
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return Error() == "AntTP's reason: leads nowhere"; }))
      << Error();
  EXPECT_EQ("anttp://my-app|Blocked|allow,allow-limited,remove", Rows());
}

// AntTP writes a new token when it starts, so this is also what a restart
// looks like.
IN_PROC_BROWSER_TEST_F(AnttpPermissionsPageBrowserTest, Reconnects) {
  SetApp(kApp, {"allowed"});
  OpenPage();
  WaitForRows("anttp://my-app|Allowed|allow-limited,block,remove");
  base::ScopedAllowBlockingForTesting allow_blocking;
  ASSERT_TRUE(base::WriteFile(token_file(), "wrong"));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return Error().starts_with("AntTP didn't accept") && Rows().empty();
  }));
  EXPECT_FALSE(IsEmptyTextShown());
  ASSERT_TRUE(base::WriteFile(token_file(), "secret-token"));
  WaitForRows("anttp://my-app|Allowed|allow-limited,block,remove");
  EXPECT_EQ("", Error());
}

IN_PROC_BROWSER_TEST_F(AnttpPermissionsPageBrowserTest, NotRunning) {
  ASSERT_TRUE(admin_server_.ShutdownAndWaitUntilComplete());
  OpenPage();
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return Error().starts_with("Can't reach AntTP."); }));
  EXPECT_FALSE(IsEmptyTextShown());
}

// Removing an app also undoes a prompt that was dismissed.
IN_PROC_BROWSER_TEST_F(AnttpPermissionsPageBrowserTest, RemovedAppAsksAgain) {
  constexpr char kWrite[] =
      "fetch('//v1.rest.api/pointer', {method: 'PUT', body: 'x'})"
      ".then(() => 'response', e => e.name)";
  auto write_and_dismiss = [&](content::WebContents* tab) {
    views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey(),
                                         kWritePromptName);
    ASSERT_EQ("TypeError", content::EvalJs(tab, kWrite));
    views::Widget* prompt = waiter.WaitIfNeededAndGet();
    views::test::WidgetDestroyedWaiter destroyed(prompt);
    prompt->CloseWithReason(views::Widget::ClosedReason::kEscKeyPressed);
    destroyed.Wait();
  };
  content::WebContents* app = web_contents();
  ASSERT_TRUE(content::NavigateToURL(app, GURL(kApp)));
  write_and_dismiss(app);

  // The app was allowed elsewhere meanwhile, and is now removed.
  SetApp(kApp, {"allowed"});
  ASSERT_TRUE(AddTabAtIndex(1, GURL(kPage), ui::PAGE_TRANSITION_TYPED));
  ASSERT_NE(app, web_contents());
  WaitForRows("anttp://my-app|Allowed|allow-limited,block,remove");
  Click("remove");
  WaitForRows("");

  browser()->GetTabStripModel()->ActivateTabAt(0);
  write_and_dismiss(app);
}

IN_PROC_BROWSER_TEST_F(AnttpPermissionsPageBrowserTest, FiltersApps) {
  SetApp("anttp://alpha", {"allowed"});
  SetApp("anttp://beta", {"blocked"});
  OpenPage();
  WaitForRows(
      "anttp://alpha|Allowed|allow-limited,block,remove\n"
      "anttp://beta|Blocked|allow,allow-limited,remove");

  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
      document.querySelector('permissions-app').shadowRoot
          .querySelector('#filter-allowed').click();)"));
  WaitForRows("anttp://alpha|Allowed|allow-limited,block,remove");

  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
      document.querySelector('permissions-app').shadowRoot
          .querySelector('#filter-blocked').click();)"));
  WaitForRows("anttp://beta|Blocked|allow,allow-limited,remove");

  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
      document.querySelector('permissions-app').shadowRoot
          .querySelector('#filter-all').click();)"));
  WaitForRows(
      "anttp://alpha|Allowed|allow-limited,block,remove\n"
      "anttp://beta|Blocked|allow,allow-limited,remove");

  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
      document.querySelector('permissions-app').shadowRoot
          .querySelector('cr-toolbar')
          .dispatchEvent(new CustomEvent('search-changed', {detail: 'alpha'}));)"));
  WaitForRows("anttp://alpha|Allowed|allow-limited,block,remove");

  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
      document.querySelector('permissions-app').shadowRoot
          .querySelector('cr-toolbar')
          .dispatchEvent(new CustomEvent('search-changed', {detail: 'zzz'}));)"));
  WaitForRows("");
  EXPECT_EQ(true, content::EvalJs(web_contents(), R"(
      Boolean(document.querySelector('permissions-app').shadowRoot
          .querySelector('#no-matches')))"));
}

IN_PROC_BROWSER_TEST_F(AnttpPermissionsPageBrowserTest,
                       UsesSharedWebUIComponentsAndAssets) {
  SetApp(kApp, {"allowed"});
  OpenPage();
  WaitForRows("anttp://my-app|Allowed|allow-limited,block,remove");
  EXPECT_EQ(true, content::EvalJs(web_contents(), R"((() => {
      const app = document.querySelector('permissions-app');
      const root = app?.shadowRoot;
      if (!root) {
        return false;
      }
      const hasSharedLink = Boolean(
          document.querySelector('link[href="/shared/anttp/page.css"]'));
      const hasToolbar = Boolean(root.querySelector('cr-toolbar'));
      const hasCard = Boolean(root.querySelector('#apps li.card'));
      const hasBadge = Boolean(root.querySelector('.badge.positive cr-icon'));
      const hasCrButton = Boolean(root.querySelector('#apps li cr-button'));
      return hasSharedLink && hasToolbar && hasCard && hasBadge && hasCrButton;
    })())"));
}

IN_PROC_BROWSER_TEST_F(AnttpPermissionsPageBrowserTest, WebPagesCannotOpenIt) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kApp)));
  // In a frame.
  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
      new Promise(resolve => {
        const frame = document.createElement('iframe');
        frame.src = 'chrome://permissions/';
        frame.onload = frame.onerror = resolve;
        document.body.append(frame);
        setTimeout(resolve, 2000);
      }))"));
  content::RenderFrameHost* frame =
      content::ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(frame);
  EXPECT_FALSE(frame->GetWebUI());
  EXPECT_NE("chrome", frame->GetLastCommittedOrigin().scheme());
  // By going to it, which is refused before anything loads.
  content::WebContentsConsoleObserver console(web_contents());
  console.SetPattern("Not allowed to load local resource: *");
  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "location.href = 'chrome://permissions/'"));
  ASSERT_TRUE(console.Wait());
  EXPECT_NE(GURL(kPage), web_contents()->GetLastCommittedURL());
  EXPECT_FALSE(web_contents()->GetPrimaryMainFrame()->GetWebUI());
}

// The token stays in the browser process: nothing the page loads or is told
// contains it.
IN_PROC_BROWSER_TEST_F(AnttpPermissionsPageBrowserTest, TokenIsNotInPage) {
  SetApp(kApp, {"allowed"});
  OpenPage();
  WaitForRows("anttp://my-app|Allowed|allow-limited,block,remove");
  EXPECT_EQ(false, content::EvalJs(web_contents(), R"((async () => {
      const urls = [
        '', 'app.js', 'app.html.js', 'app.css.js',
        'shared/anttp/page.css', 'shared/anttp/shared_style.css.js',
        'anttp_permissions.mojom-webui.js',
      ].map(file => 'chrome://permissions/' + file);
      // fetch() doesn't support chrome://.
      const load = url => new Promise((resolve, reject) => {
        const request = new XMLHttpRequest();
        request.onload = () => resolve(request.responseText);
        request.onerror = reject;
        request.open('GET', url);
        request.send();
      });
      const texts = await Promise.all(urls.map(load));
      if (!texts.some(t => t.includes('listApps'))) {
        return 'the page\'s files were not checked';
      }
      const {PermissionsPageHandler} = await import(
          'chrome://permissions/anttp_permissions.mojom-webui.js');
      const answer = await PermissionsPageHandler.getRemote().listApps();
      const shadowHtml =
          document.querySelector('permissions-app')?.shadowRoot?.innerHTML ||
          '';
      texts.push(
          JSON.stringify(answer), document.documentElement.outerHTML,
          shadowHtml);
      return texts.some(t => t.includes('secret-token'));
    })())"));
}

}  // namespace
}  // namespace anttp
