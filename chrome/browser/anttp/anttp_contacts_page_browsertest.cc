// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Checks chrome://contacts against a stand-in for AntTP: listing, ordering,
// filtering, expanding, adding, editing, blocking, removing, live updates
// across tabs, deep-linking, offline reconnect, nickname warnings, and that
// web pages can't get at the page or the admin token.

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/run_until.h"
#include "base/thread_annotations.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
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
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace anttp {
namespace {

using net::test_server::BasicHttpResponse;
using net::test_server::HttpRequest;
using net::test_server::HttpResponse;
using net::test_server::HttpResponseDelegate;

constexpr char kPage[] = "chrome://contacts/";
constexpr char kApp[] = "anttp://my-app/";
constexpr char kAliceId[] =
    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char kBobId[] =
    "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
constexpr char kCarolId[] =
    "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc";
constexpr char kUnknownId[] =
    "dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd";

// Asynchronous HTTP response used to hold GET /contacts?after=<rev> until
// a contact changes.
class WatchHttpResponse : public HttpResponse {
 public:
  using RegisterCallback =
      base::OnceCallback<void(scoped_refptr<base::SequencedTaskRunner>,
                              base::WeakPtr<HttpResponseDelegate>)>;

  explicit WatchHttpResponse(RegisterCallback on_register)
      : on_register_(std::move(on_register)) {}
  ~WatchHttpResponse() override = default;

  void SendResponse(base::WeakPtr<HttpResponseDelegate> delegate) override {
    std::move(on_register_)
        .Run(base::SequencedTaskRunner::GetCurrentDefault(),
             std::move(delegate));
  }

 private:
  RegisterCallback on_register_;
};

class AnttpContactsPageBrowserTest : public InProcessBrowserTest {
 protected:
  struct ContactEntry {
    std::string identity;
    std::optional<std::string> nickname;
    std::string state = "known";
    std::optional<std::string> notes;
    std::string created = "2026-12-30T10:00:00Z";
    std::string updated = "2026-12-30T10:00:00Z";
    std::string public_key = std::string(64, '9');
    std::string head;
    std::string key_status = "current";
    std::map<std::string, std::string> claims;
    std::string resolved = "2026-12-30T10:05:00Z";
  };

  void SetUp() override {
    ASSERT_TRUE(directory_.CreateUniqueTempDir());
    ASSERT_TRUE(base::WriteFile(token_file(), "secret-token"));
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        &AnttpContactsPageBrowserTest::HandleProxy, base::Unretained(this)));
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());
    admin_server_.RegisterRequestHandler(base::BindRepeating(
        &AnttpContactsPageBrowserTest::HandleAdmin, base::Unretained(this)));
    ASSERT_TRUE(admin_server_.InitializeAndListen());
    InProcessBrowserTest::SetUp();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitchASCII(
        "proxy-server", embedded_test_server()->host_port_pair().ToString());
    command_line->AppendSwitchASCII("proxy-bypass-list", "<-loopback>");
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

  void PutContact(ContactEntry entry) {
    if (entry.head.empty()) {
      entry.head = entry.identity;
    }
    std::vector<Waiter> waiters;
    std::string body;
    {
      base::AutoLock lock(lock_);
      contacts_[entry.identity] = std::move(entry);
      ++revision_;
      body = SerializeListLocked();
      waiters.swap(waiters_);
    }
    WakeWaiters(std::move(waiters), std::move(body));
  }

  std::optional<ContactEntry> GetStoredContact(const std::string& identity) {
    base::AutoLock lock(lock_);
    auto it = contacts_.find(identity);
    if (it == contacts_.end()) {
      return std::nullopt;
    }
    return it->second;
  }

  void OpenPage(const std::string& url = kPage) {
    ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(url)));
  }

  // Returns "nickname|state|keyStatus" for each rendered card, one per line.
  std::string Cards(content::WebContents* tab = nullptr) {
    if (!tab) {
      tab = web_contents();
    }
    return content::EvalJs(tab, R"(
      (() => {
        const app = document.querySelector('contacts-app');
        if (!app || !app.shadowRoot) return '';
        const list = app.shadowRoot.querySelector('#contacts-list');
        if (!list) return '';
        return [...list.querySelectorAll('contact-card')].map(card => {
          const root = card.shadowRoot;
          if (!root) return '';
          return [
            root.querySelector('.nickname').textContent.trim(),
            root.querySelector('.badge.state-known, .badge.state-blocked')
                .textContent.trim(),
            root.querySelector('.badge[class*="key-"]').textContent.trim(),
          ].join('|');
        }).filter(Boolean).join('\n');
      })()
    )")
        .ExtractString();
  }

  void WaitForCards(std::string_view expected,
                    content::WebContents* tab = nullptr) {
    EXPECT_TRUE(base::test::RunUntil([&] { return Cards(tab) == expected; }))
        << "Actual cards:\n"
        << Cards(tab);
  }

  std::string ConnectionError(content::WebContents* tab = nullptr) {
    if (!tab) {
      tab = web_contents();
    }
    return content::EvalJs(tab, R"(
      (() => {
        const app = document.querySelector('contacts-app');
        const el = app?.shadowRoot?.querySelector('#connection-error');
        return el ? el.textContent.trim() : '';
      })()
    )")
        .ExtractString();
  }

  net::EmbeddedTestServer admin_server_;

 private:
  struct Waiter {
    scoped_refptr<base::SequencedTaskRunner> task_runner;
    base::WeakPtr<HttpResponseDelegate> delegate;
  };

  static base::DictValue ToDict(const ContactEntry& entry) {
    base::DictValue dict;
    dict.Set("identity", entry.identity);
    if (entry.nickname) {
      dict.Set("nickname", *entry.nickname);
    }
    dict.Set("state", entry.state);
    if (entry.notes) {
      dict.Set("notes", *entry.notes);
    }
    dict.Set("created", entry.created);
    dict.Set("updated", entry.updated);
    dict.Set("public_key", entry.public_key);
    dict.Set("head", entry.head);
    dict.Set("key_status", entry.key_status);
    base::DictValue claims;
    for (const auto& [k, v] : entry.claims) {
      claims.Set(k, v);
    }
    dict.Set("claims", std::move(claims));
    dict.Set("resolved", entry.resolved);
    return dict;
  }

  std::string SerializeListLocked() const EXCLUSIVE_LOCKS_REQUIRED(lock_) {
    base::ListValue list;
    for (const auto& [_, entry] : contacts_) {
      list.Append(ToDict(entry));
    }
    base::DictValue dict;
    dict.Set("revision", static_cast<double>(revision_));
    dict.Set("contacts", std::move(list));
    return *base::WriteJson(dict);
  }

  static void WakeWaiters(std::vector<Waiter> waiters, std::string body) {
    for (Waiter& waiter : waiters) {
      waiter.task_runner->PostTask(
          FROM_HERE,
          base::BindOnce(
              [](base::WeakPtr<HttpResponseDelegate> delegate,
                 std::string body) {
                if (delegate) {
                  delegate->SendHeadersContentAndFinish(
                      net::HTTP_OK, "OK",
                      {{"Content-Type", "application/json"}}, body);
                }
              },
              std::move(waiter.delegate), body));
    }
  }

  void RegisterWaiter(uint64_t after_revision,
                      scoped_refptr<base::SequencedTaskRunner> task_runner,
                      base::WeakPtr<HttpResponseDelegate> delegate) {
    std::optional<std::string> immediate_body;
    {
      base::AutoLock lock(lock_);
      if (revision_ != after_revision) {
        immediate_body = SerializeListLocked();
      } else {
        waiters_.push_back(Waiter{std::move(task_runner), std::move(delegate)});
        return;
      }
    }
    if (delegate) {
      delegate->SendHeadersContentAndFinish(
          net::HTTP_OK, "OK", {{"Content-Type", "application/json"}},
          *immediate_body);
    }
  }

  std::unique_ptr<HttpResponse> HandleProxy(const HttpRequest& request) {
    if (request.method == net::test_server::METHOD_CONNECT) {
      return nullptr;
    }
    auto response = std::make_unique<BasicHttpResponse>();
    response->set_content_type("text/html");
    response->set_content("<html><body>App</body></html>");
    return response;
  }

  std::unique_ptr<HttpResponse> HandleAdmin(const HttpRequest& request) {
    auto response = std::make_unique<BasicHttpResponse>();
    response->set_content_type("application/json");
    auto token = request.headers.find("Authorization");
    if (request.headers.contains("Origin") || token == request.headers.end() ||
        token->second != "Bearer secret-token") {
      response->set_code(net::HTTP_UNAUTHORIZED);
      response->set_content(R"({"error": "unauthorized"})");
      return response;
    }

    const GURL url = request.GetURL();
    if (url.path() == "/contacts" &&
        request.method == net::test_server::METHOD_GET) {
      std::string after_str;
      if (net::GetValueForKeyInQuery(url, "after", &after_str)) {
        uint64_t after = 0;
        base::StringToUint64(after_str, &after);
        {
          base::AutoLock lock(lock_);
          if (revision_ != after) {
            response->set_content(SerializeListLocked());
            return response;
          }
        }
        return std::make_unique<WatchHttpResponse>(base::BindOnce(
            &AnttpContactsPageBrowserTest::RegisterWaiter,
            base::Unretained(this), after));
      }
      base::AutoLock lock(lock_);
      std::string identity;
      if (net::GetValueForKeyInQuery(url, "identity", &identity)) {
        auto it = contacts_.find(base::ToLowerASCII(identity));
        if (it == contacts_.end()) {
          response->set_code(net::HTTP_NOT_FOUND);
          response->set_content(R"({"error": "not found"})");
          return response;
        }
        response->set_content(*base::WriteJson(ToDict(it->second)));
        return response;
      }
      response->set_content(SerializeListLocked());
      return response;
    }

    if (url.path() == "/contacts" &&
        request.method == net::test_server::METHOD_POST) {
      std::optional<base::DictValue> body =
          base::JSONReader::ReadDict(request.content, base::JSON_PARSE_RFC);
      if (!body || !body->FindString("address")) {
        response->set_code(net::HTTP_BAD_REQUEST);
        response->set_content(R"({"error": "invalid"})");
        return response;
      }
      std::string id = base::ToLowerASCII(*body->FindString("address"));
      std::vector<Waiter> waiters;
      std::string list_body;
      {
        base::AutoLock lock(lock_);
        if (contacts_.contains(id)) {
          response->set_code(net::HTTP_CONFLICT);
          base::DictValue err;
          err.Set("error", "[" + id + "] is already a contact");
          err.Set("identity", id);
          response->set_content(*base::WriteJson(err));
          return response;
        }
        ContactEntry entry;
        entry.identity = id;
        entry.head = id;
        if (const std::string* nick = body->FindString("nickname")) {
          entry.nickname = *nick;
        }
        if (const std::string* state = body->FindString("state")) {
          entry.state = *state;
        }
        if (const std::string* notes = body->FindString("notes")) {
          if (!notes->empty()) {
            entry.notes = *notes;
          }
        }
        entry.created = "2026-12-31T12:00:00Z";
        entry.updated = "2026-12-31T12:00:00Z";
        contacts_[id] = entry;
        ++revision_;
        list_body = SerializeListLocked();
        waiters.swap(waiters_);
        response->set_code(net::HTTP_CREATED);
        response->set_content(*base::WriteJson(ToDict(entry)));
      }
      WakeWaiters(std::move(waiters), std::move(list_body));
      return response;
    }

    if (url.path() == "/contacts" &&
        request.method == net::test_server::METHOD_PUT) {
      std::optional<base::DictValue> body =
          base::JSONReader::ReadDict(request.content, base::JSON_PARSE_RFC);
      if (!body || !body->FindString("identity")) {
        response->set_code(net::HTTP_BAD_REQUEST);
        response->set_content(R"({"error": "invalid"})");
        return response;
      }
      std::string id = base::ToLowerASCII(*body->FindString("identity"));
      std::vector<Waiter> waiters;
      std::string list_body;
      {
        base::AutoLock lock(lock_);
        auto it = contacts_.find(id);
        if (it == contacts_.end()) {
          response->set_code(net::HTTP_NOT_FOUND);
          response->set_content(R"({"error": "not found"})");
          return response;
        }
        if (const std::string* nick = body->FindString("nickname")) {
          it->second.nickname = *nick;
        }
        if (const std::string* state = body->FindString("state")) {
          it->second.state = *state;
        }
        if (const std::string* notes = body->FindString("notes")) {
          if (notes->empty()) {
            it->second.notes.reset();
          } else {
            it->second.notes = *notes;
          }
        }
        it->second.updated = "2026-12-31T13:00:00Z";
        ++revision_;
        list_body = SerializeListLocked();
        waiters.swap(waiters_);
        response->set_content(*base::WriteJson(ToDict(it->second)));
      }
      WakeWaiters(std::move(waiters), std::move(list_body));
      return response;
    }

    if (url.path() == "/contacts" &&
        request.method == net::test_server::METHOD_DELETE) {
      std::string identity;
      if (!net::GetValueForKeyInQuery(url, "identity", &identity)) {
        response->set_code(net::HTTP_BAD_REQUEST);
        response->set_content(R"({"error": "missing identity"})");
        return response;
      }
      std::string id = base::ToLowerASCII(identity);
      std::vector<Waiter> waiters;
      std::string list_body;
      {
        base::AutoLock lock(lock_);
        auto it = contacts_.find(id);
        if (it == contacts_.end()) {
          response->set_code(net::HTTP_NOT_FOUND);
          response->set_content(R"({"error": "not found"})");
          return response;
        }
        ContactEntry removed = std::move(it->second);
        contacts_.erase(it);
        ++revision_;
        list_body = SerializeListLocked();
        waiters.swap(waiters_);
        response->set_content(*base::WriteJson(ToDict(removed)));
      }
      WakeWaiters(std::move(waiters), std::move(list_body));
      return response;
    }

    if (url.path() == "/contacts/refresh" &&
        request.method == net::test_server::METHOD_POST) {
      std::string identity;
      std::vector<Waiter> waiters;
      std::string list_body;
      if (net::GetValueForKeyInQuery(url, "identity", &identity)) {
        std::string id = base::ToLowerASCII(identity);
        {
          base::AutoLock lock(lock_);
          auto it = contacts_.find(id);
          if (it == contacts_.end()) {
            response->set_code(net::HTTP_NOT_FOUND);
            response->set_content(R"({"error": "not found"})");
            return response;
          }
          it->second.resolved = "2026-12-31T14:00:00Z";
          ++revision_;
          list_body = SerializeListLocked();
          waiters.swap(waiters_);
          response->set_content(*base::WriteJson(ToDict(it->second)));
        }
        WakeWaiters(std::move(waiters), std::move(list_body));
        return response;
      }
      {
        base::AutoLock lock(lock_);
        ++revision_;
        list_body = SerializeListLocked();
        waiters.swap(waiters_);
        base::DictValue dict =
            *base::JSONReader::ReadDict(list_body, base::JSON_PARSE_RFC);
        dict.Set("failed", base::ListValue());
        response->set_content(*base::WriteJson(dict));
      }
      WakeWaiters(std::move(waiters), std::move(list_body));
      return response;
    }

    response->set_code(net::HTTP_NOT_FOUND);
    response->set_content(R"({"error": "not found"})");
    return response;
  }

  base::ScopedTempDir directory_;
  base::Lock lock_;
  uint64_t revision_ GUARDED_BY(lock_) = 1;
  std::map<std::string, ContactEntry> contacts_ GUARDED_BY(lock_);
  std::vector<Waiter> waiters_ GUARDED_BY(lock_);
};

IN_PROC_BROWSER_TEST_F(AnttpContactsPageBrowserTest,
                       ListsOrdersAndFiltersContacts) {
  PutContact({.identity = kCarolId,
              .nickname = "Carol",
              .state = "known",
              .notes = "Met at conference",
              .created = "2026-12-30T08:00:00Z",
              .updated = "2026-12-30T12:00:00Z",
              .key_status = "compromised",
              .claims = {{"bio", "rust developer"}}});
  PutContact({.identity = kAliceId,
              .nickname = "Alice",
              .state = "known",
              .notes = "Phone check",
              .created = "2026-12-30T10:00:00Z",
              .updated = "2026-12-30T10:00:00Z",
              .key_status = "current",
              .claims = {{"handle", "wonderland"}}});
  PutContact({.identity = kBobId,
              .nickname = "Bob",
              .state = "blocked",
              .notes = "Spammer",
              .created = "2026-12-30T09:00:00Z",
              .updated = "2026-12-30T11:00:00Z",
              .key_status = "unresolved"});

  OpenPage();

  // Default order is by nickname.
  WaitForCards(
      "Alice|Known|Key current\n"
      "Bob|Blocked|Key unresolved\n"
      "Carol|Known|Key compromised");

  // Reorder by date added (newest first): Alice, Bob, Carol.
  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
    const sel = document.querySelector('contacts-app')
        .shadowRoot.querySelector('#sort-select');
    sel.value = 'created';
    sel.dispatchEvent(new Event('change'));
  )"));
  WaitForCards(
      "Alice|Known|Key current\n"
      "Bob|Blocked|Key unresolved\n"
      "Carol|Known|Key compromised");

  // Reorder by last changed (newest first): Carol, Bob, Alice.
  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
    const sel = document.querySelector('contacts-app')
        .shadowRoot.querySelector('#sort-select');
    sel.value = 'updated';
    sel.dispatchEvent(new Event('change'));
  )"));
  WaitForCards(
      "Carol|Known|Key compromised\n"
      "Bob|Blocked|Key unresolved\n"
      "Alice|Known|Key current");

  // Reorder by key status (compromised, unresolved, current).
  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
    const sel = document.querySelector('contacts-app')
        .shadowRoot.querySelector('#sort-select');
    sel.value = 'key_status';
    sel.dispatchEvent(new Event('change'));
  )"));
  WaitForCards(
      "Carol|Known|Key compromised\n"
      "Bob|Blocked|Key unresolved\n"
      "Alice|Known|Key current");

  // Filter by state: known only, then blocked only, then all.
  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
    document.querySelector('contacts-app')
        .shadowRoot.querySelector('#filter-known').click();
  )"));
  WaitForCards(
      "Carol|Known|Key compromised\n"
      "Alice|Known|Key current");

  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
    document.querySelector('contacts-app')
        .shadowRoot.querySelector('#filter-blocked').click();
  )"));
  WaitForCards("Bob|Blocked|Key unresolved");

  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
    document.querySelector('contacts-app')
        .shadowRoot.querySelector('#filter-all').click();
  )"));

  // Filter by text matching a claim value ("wonderland"), a note ("conference"),
  // and an identity address prefix ("bbbb").
  auto set_search = [&](const std::string& query) {
    ASSERT_TRUE(content::ExecJs(
        web_contents(),
        base::StrCat({"document.querySelector('contacts-app').shadowRoot"
                      ".querySelector('cr-toolbar').dispatchEvent("
                      "new CustomEvent('search-changed', {detail: '",
                      query, "'}));"})));
  };
  set_search("wonderland");
  WaitForCards("Alice|Known|Key current");
  set_search("conference");
  WaitForCards("Carol|Known|Key compromised");
  set_search("bbbbbbbb");
  WaitForCards("Bob|Blocked|Key unresolved");
}

IN_PROC_BROWSER_TEST_F(AnttpContactsPageBrowserTest,
                       ExpandsCardAndRendersClaimsAsUntrustedPlainText) {
  PutContact(
      {.identity = kAliceId,
       .nickname = "Alice",
       .state = "known",
       .notes = "Checked over phone",
       .public_key = "1234567890abcdef" + std::string(100, 'a') + "fedcba987654",
       .head = kBobId,
       .key_status = "current",
       .claims = {{"website", "https://evil.example/<script>alert(1)</script>"},
                  {"nickname", "<b>Fake</b>"}}});

  OpenPage();
  WaitForCards("Alice|Known|Key current");

  // Click card header to expand it.
  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
    document.querySelector('contacts-app').shadowRoot
        .querySelector('#contacts-list contact-card').shadowRoot
        .querySelector('.card-header').click();
  )"));

  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(web_contents(), R"(
      Boolean(document.querySelector('contacts-app').shadowRoot
          .querySelector('#contacts-list contact-card')?.shadowRoot
          ?.querySelector('.card-details'))
    )")
        .ExtractBool();
  }));

  // Public key is shortened and has a copy button.
  EXPECT_TRUE(content::EvalJs(web_contents(), R"(
    (() => {
      const details = document.querySelector('contacts-app').shadowRoot
          .querySelector('#contacts-list contact-card').shadowRoot
          .querySelector('.card-details');
      const pk = details.querySelector('.detail-public-key');
      return pk.textContent.includes('\u2026') &&
             Boolean(pk.querySelector('.copy-public-key'));
    })()
  )")
                  .ExtractBool());

  // Claims are labelled as untrusted/claimed and rendered as plain text with
  // no links or injected HTML elements.
  EXPECT_TRUE(content::EvalJs(web_contents(), R"(
    (() => {
      const claims = document.querySelector('contacts-app').shadowRoot
          .querySelector('#contacts-list contact-card').shadowRoot
          .querySelector('.detail-claims');
      return claims.textContent.includes('Claimed by this identity') &&
             claims.textContent.includes('https://evil.example/<script>alert(1)</script>') &&
             claims.textContent.includes('<b>Fake</b>') &&
             claims.querySelectorAll('a, script, b').length === 0;
    })()
  )")
                  .ExtractBool());
}

IN_PROC_BROWSER_TEST_F(AnttpContactsPageBrowserTest,
                       AddEditBlockRemoveUpdatesAllOpenTabsAndWarnsOnLookalike) {
  PutContact({.identity = kAliceId, .nickname = "Alice", .state = "known"});

  // Open two chrome://contacts tabs to verify live sync across all open pages.
  OpenPage();
  content::WebContents* tab1 = web_contents();
  WaitForCards("Alice|Known|Key current", tab1);

  ASSERT_TRUE(AddTabAtIndex(1, GURL(kPage), ui::PAGE_TRANSITION_TYPED));
  content::WebContents* tab2 = web_contents();
  ASSERT_NE(tab1, tab2);
  WaitForCards("Alice|Known|Key current", tab2);

  // Open Add dialog on tab2 and type a lookalike nickname ("A1ice").
  ASSERT_TRUE(content::ExecJs(tab2, R"(
    document.querySelector('contacts-app').shadowRoot
        .querySelector('#add-contact-button').click();
  )"));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(tab2, R"(
      Boolean(document.querySelector('contacts-app').shadowRoot
          .querySelector('#edit-dialog'))
    )")
        .ExtractBool();
  }));
  ASSERT_TRUE(content::ExecJs(tab2, R"(
    const root = document.querySelector('contacts-app').shadowRoot;
    const nick = root.querySelector('#input-nickname');
    nick.value = 'A1ice';
    nick.dispatchEvent(new CustomEvent('value-changed', {detail: {value: 'A1ice'}}));
  )"));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(tab2, R"(
      const w = document.querySelector('contacts-app').shadowRoot
          .querySelector('#nickname-warning');
      Boolean(w && w.textContent.includes('Alice'));
    )")
        .ExtractBool();
  }));

  // Save Bob as a new contact on tab2.
  ASSERT_TRUE(content::ExecJs(
      tab2, base::StrCat({R"(
    const root = document.querySelector('contacts-app').shadowRoot;
    const addr = root.querySelector('#input-address');
    addr.value = ')",
                          kBobId, R"(';
    addr.dispatchEvent(new CustomEvent('value-changed', {detail: {value: ')",
                          kBobId, R"('}}));
    const nick = root.querySelector('#input-nickname');
    nick.value = 'Bob';
    nick.dispatchEvent(new CustomEvent('value-changed', {detail: {value: 'Bob'}}));
  )"})));
  ASSERT_TRUE(content::ExecJs(tab2, R"(
    document.querySelector('contacts-app').shadowRoot
        .querySelector('#save-contact-button').click();
  )"));

  // Both tab2 and tab1 receive the update via the browser-process watcher.
  WaitForCards(
      "Alice|Known|Key current\n"
      "Bob|Known|Key current",
      tab2);
  WaitForCards(
      "Alice|Known|Key current\n"
      "Bob|Known|Key current",
      tab1);

  // Block Bob from tab2 (Bob is already expanded after adding).
  ASSERT_TRUE(content::ExecJs(tab2, base::StrCat({R"(
    document.querySelector('contacts-app').shadowRoot
        .querySelector('contact-card[data-identity=")",
                                                  kBobId,
                                                  R"("]').shadowRoot
        .querySelector('.action-toggle-block').click();
  )"})));
  WaitForCards(
      "Alice|Known|Key current\n"
      "Bob|Blocked|Key current",
      tab1);
  ASSERT_TRUE(GetStoredContact(kBobId));
  EXPECT_EQ("blocked", GetStoredContact(kBobId)->state);

  // Remove Bob from tab2.
  ASSERT_TRUE(content::ExecJs(tab2, base::StrCat({R"(
    document.querySelector('contacts-app').shadowRoot
        .querySelector('contact-card[data-identity=")",
                                                  kBobId,
                                                  R"("]').shadowRoot
        .querySelector('.action-remove').click();
  )"})));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(tab2, R"(
      Boolean(document.querySelector('contacts-app').shadowRoot
          .querySelector('#confirm-remove-button'))
    )")
        .ExtractBool();
  }));
  ASSERT_TRUE(content::ExecJs(tab2, R"(
    document.querySelector('contacts-app').shadowRoot
        .querySelector('#confirm-remove-button').click();
  )"));
  WaitForCards("Alice|Known|Key current", tab1);
  WaitForCards("Alice|Known|Key current", tab2);
  EXPECT_FALSE(GetStoredContact(kBobId).has_value());
}

IN_PROC_BROWSER_TEST_F(AnttpContactsPageBrowserTest,
                       DeepLinkExpandsExistingOrOffersToAddUnknown) {
  PutContact({.identity = kAliceId, .nickname = "Alice", .state = "known"});

  // Existing identity: card is expanded automatically.
  OpenPage(base::StrCat({kPage, "?identity=", kAliceId}));
  WaitForCards("Alice|Known|Key current");
  EXPECT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(
               web_contents(),
               base::StrCat({R"(
      Boolean(document.querySelector('contacts-app').shadowRoot
          .querySelector('contact-card[data-identity=")",
                             kAliceId,
                             R"("]')?.shadowRoot?.querySelector('.card-details'))
    )"}))
        .ExtractBool();
  }));

  // Unknown identity: Add dialog opens pre-filled with that identity.
  OpenPage(base::StrCat({kPage, "?identity=", kUnknownId}));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(web_contents(), R"(
      (() => {
        const input = document.querySelector('contacts-app')?.shadowRoot
            ?.querySelector('#input-address');
        return input ? input.value : '';
      })()
    )")
               .ExtractString() == kUnknownId;
  }));
}

IN_PROC_BROWSER_TEST_F(AnttpContactsPageBrowserTest,
                       ShowsOfflineAndReconnects) {
  PutContact({.identity = kAliceId, .nickname = "Alice", .state = "known"});
  OpenPage();
  WaitForCards("Alice|Known|Key current");

  // Simulate a token mismatch after an AntTP restart by replacing the token
  // file, waking the active watch so the next request fails with 401, and
  // then restoring the token to verify automatic reconnection.
  base::ScopedAllowBlockingForTesting allow_blocking;
  ASSERT_TRUE(base::WriteFile(token_file(), "wrong-token"));
  PutContact({.identity = kBobId, .nickname = "Bob", .state = "known"});
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return ConnectionError().starts_with("AntTP didn't accept"); }))
      << ConnectionError();

  ASSERT_TRUE(base::WriteFile(token_file(), "secret-token"));
  EXPECT_TRUE(base::test::RunUntil([&] { return ConnectionError().empty(); }))
      << ConnectionError();
  WaitForCards(
      "Alice|Known|Key current\n"
      "Bob|Known|Key current");
}

IN_PROC_BROWSER_TEST_F(AnttpContactsPageBrowserTest, NotRunning) {
  ASSERT_TRUE(admin_server_.ShutdownAndWaitUntilComplete());
  OpenPage();
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return ConnectionError().starts_with("Can't reach AntTP."); }))
      << ConnectionError();
}

IN_PROC_BROWSER_TEST_F(AnttpContactsPageBrowserTest,
                       EditConflictAndRefreshContacts) {
  PutContact({.identity = kAliceId,
              .nickname = "Alice",
              .state = "known",
              .notes = "Initial note"});
  OpenPage();
  WaitForCards("Alice|Known|Key current");

  // Expand Alice and click Edit.
  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
    document.querySelector('contacts-app').shadowRoot
        .querySelector('#contacts-list contact-card').shadowRoot
        .querySelector('.card-header').click();
  )"));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(web_contents(), R"(
      Boolean(document.querySelector('contacts-app').shadowRoot
          .querySelector('#contacts-list contact-card')?.shadowRoot
          ?.querySelector('.action-edit'))
    )")
        .ExtractBool();
  }));
  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
    document.querySelector('contacts-app').shadowRoot
        .querySelector('#contacts-list contact-card').shadowRoot
        .querySelector('.action-edit').click();
  )"));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(web_contents(), R"(
      Boolean(document.querySelector('contacts-app').shadowRoot
          .querySelector('#edit-dialog'))
    )")
        .ExtractBool();
  }));

  // Update nickname and clear notes.
  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
    const root = document.querySelector('contacts-app').shadowRoot;
    const nick = root.querySelector('#input-nickname');
    nick.value = 'Alice Updated';
    nick.dispatchEvent(new CustomEvent('value-changed',
        {detail: {value: 'Alice Updated'}}));
    const notes = root.querySelector('#input-notes');
    notes.value = '';
    notes.dispatchEvent(new CustomEvent('value-changed', {detail: {value: ''}}));
    root.querySelector('#save-contact-button').click();
  )"));
  WaitForCards("Alice Updated|Known|Key current");
  ASSERT_TRUE(GetStoredContact(kAliceId));
  EXPECT_EQ("Alice Updated", GetStoredContact(kAliceId)->nickname);
  EXPECT_FALSE(GetStoredContact(kAliceId)->notes.has_value());

  // Refresh single contact and Refresh all.
  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
    document.querySelector('contacts-app').shadowRoot
        .querySelector('#contacts-list contact-card').shadowRoot
        .querySelector('.action-refresh').click();
  )"));
  EXPECT_TRUE(base::test::RunUntil([&] {
    auto stored = GetStoredContact(kAliceId);
    return stored && stored->resolved == "2026-12-31T14:00:00Z";
  }));
  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
    document.querySelector('contacts-app').shadowRoot
        .querySelector('#refresh-all-button').click();
  )"));

  // Collapse Alice, then attempt to add Alice again (409 Conflict) and click
  // "Show contact" to expand Alice.
  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
    document.querySelector('contacts-app').shadowRoot
        .querySelector('#contacts-list contact-card').shadowRoot
        .querySelector('.card-header').click();
  )"));
  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
    document.querySelector('contacts-app').shadowRoot
        .querySelector('#add-contact-button').click();
  )"));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(web_contents(), R"(
      Boolean(document.querySelector('contacts-app').shadowRoot
          .querySelector('#input-address'))
    )")
        .ExtractBool();
  }));
  ASSERT_TRUE(content::ExecJs(
      web_contents(), base::StrCat({R"(
    (async () => {
      const app = document.querySelector('contacts-app');
      const root = app.shadowRoot;
      const addr = root.querySelector('#input-address');
      addr.value = ')",
                                    kAliceId, R"(';
      addr.dispatchEvent(new CustomEvent('value-changed', {detail: {value: ')",
                                    kAliceId, R"('}}));
      const nick = root.querySelector('#input-nickname');
      nick.value = 'Duplicate';
      nick.dispatchEvent(new CustomEvent('value-changed',
          {detail: {value: 'Duplicate'}}));
      await app.updateComplete;
      root.querySelector('#save-contact-button').click();
    })()
  )"})));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(web_contents(), R"(
      Boolean(document.querySelector('contacts-app').shadowRoot
          .querySelector('#jump-existing-button'))
    )")
        .ExtractBool();
  }));
  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
    document.querySelector('contacts-app').shadowRoot
        .querySelector('#jump-existing-button').click();
  )"));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(web_contents(), R"(
      Boolean(document.querySelector('contacts-app').shadowRoot
          .querySelector('#contacts-list contact-card')?.shadowRoot
          ?.querySelector('.card-details'))
    )")
        .ExtractBool();
  }));
}

IN_PROC_BROWSER_TEST_F(AnttpContactsPageBrowserTest,
                       WebPagesCannotOpenOrFrameItAndTokenStaysPrivate) {
  PutContact({.identity = kAliceId, .nickname = "Alice", .state = "known"});

  // Web pages cannot frame chrome://contacts or navigate to it.
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kApp)));
  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
      new Promise(resolve => {
        const frame = document.createElement('iframe');
        frame.src = 'chrome://contacts/';
        frame.onload = frame.onerror = resolve;
        document.body.append(frame);
        setTimeout(resolve, 2000);
      }))"));
  content::RenderFrameHost* frame =
      content::ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(frame);
  EXPECT_FALSE(frame->GetWebUI());
  EXPECT_NE("chrome", frame->GetLastCommittedOrigin().scheme());

  content::WebContentsConsoleObserver console(web_contents());
  console.SetPattern("Not allowed to load local resource: *");
  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "location.href = 'chrome://contacts/'"));
  ASSERT_TRUE(console.Wait());
  EXPECT_NE(GURL(kPage), web_contents()->GetLastCommittedURL());
  EXPECT_FALSE(web_contents()->GetPrimaryMainFrame()->GetWebUI());

  // The admin token never appears in any resource loaded by chrome://contacts.
  OpenPage();
  WaitForCards("Alice|Known|Key current");
  EXPECT_EQ(false, content::EvalJs(web_contents(), R"((async () => {
      const urls = ['', 'app.js', 'anttp_contacts.mojom-webui.js']
          .map(file => 'chrome://contacts/' + file);
      const load = url => new Promise((resolve, reject) => {
        const request = new XMLHttpRequest();
        request.onload = () => resolve(request.responseText);
        request.onerror = reject;
        request.open('GET', url);
        request.send();
      });
      const texts = await Promise.all(urls.map(load));
      const app = document.querySelector('contacts-app');
      texts.push(document.documentElement.outerHTML, app.shadowRoot.innerHTML);
      return texts.some(t => t.includes('secret-token'));
    })())"));
}

}  // namespace
}  // namespace anttp
