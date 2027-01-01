// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/anttp_admin_client.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "net/base/net_errors.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace anttp {
namespace {

using AppFuture = base::test::TestFuture<base::expected<AppSettings, AdminError>>;
using AppsFuture =
    base::test::TestFuture<base::expected<std::vector<AppSettings>, AdminError>>;

constexpr char kApp[] = "anttp://my-app";
constexpr char kAppsUrl[] = "http://127.0.0.1:18886/apps";
constexpr char kAppUrl[] =
    "http://127.0.0.1:18886/apps?origin=anttp%3A%2F%2Fmy-app";

class AnttpAdminClientTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(directory_.CreateUniqueTempDir());
    ASSERT_TRUE(base::WriteFile(token_file(), "secret\n"));
    network_.SetInterceptor(base::BindRepeating(
        [](std::vector<network::ResourceRequest>* requests,
           const network::ResourceRequest& request) {
          requests->push_back(request);
        },
        &requests_));
    client_ = std::make_unique<AnttpAdminClient>(
        AnttpAdminClient::Config{.port = 18886, .token_file = token_file()},
        base::BindLambdaForTesting(
            [this]() -> scoped_refptr<network::SharedURLLoaderFactory> {
              return network_.GetSafeWeakWrapper();
            }));
  }

  base::FilePath token_file() {
    return directory_.GetPath().AppendASCII("admin-token");
  }

  std::string Authorization(size_t index) {
    return requests_.at(index)
        .headers.GetHeader(net::HttpRequestHeaders::kAuthorization)
        .value_or("");
  }

  base::test::TaskEnvironment task_environment_;
  base::ScopedTempDir directory_;
  network::TestURLLoaderFactory network_;
  std::vector<network::ResourceRequest> requests_;
  std::unique_ptr<AnttpAdminClient> client_;
};

TEST_F(AnttpAdminClientTest, GetApp) {
  network_.AddResponse(kAppUrl,
                       R"({"origin": "anttp://my-app", "write": "undecided"})");
  AppFuture future;
  client_->GetApp(kApp, future.GetCallback());
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(kApp, future.Get()->origin);
  EXPECT_EQ(WritePermission::kUndecided, future.Get()->write);

  ASSERT_EQ(1u, requests_.size());
  EXPECT_EQ("GET", requests_[0].method);
  EXPECT_EQ("Bearer secret", Authorization(0));
  // AntTP refuses requests that have one.
  EXPECT_FALSE(requests_[0].headers.HasHeader("Origin"));
  EXPECT_FALSE(requests_[0].request_initiator);
  EXPECT_EQ(network::mojom::RedirectMode::kError, requests_[0].redirect_mode);
}

TEST_F(AnttpAdminClientTest, ListApps) {
  network_.AddResponse(kAppsUrl, R"({"apps": [
      {"origin": "anttp://my-app", "write": "allowed", "content": "abc"},
      {"origin": "anttp://localhost:4200", "write": "allowed",
       "expires_in": 900},
      {"origin": "none", "write": "blocked"}]})");
  AppsFuture future;
  client_->ListApps(future.GetCallback());
  ASSERT_TRUE(future.Get().has_value());
  const std::vector<AppSettings>& apps = *future.Get();
  ASSERT_EQ(3u, apps.size());
  EXPECT_EQ(WritePermission::kAllowed, apps[0].write);
  EXPECT_EQ("abc", apps[0].content);
  EXPECT_FALSE(apps[0].expires_in);
  EXPECT_EQ(base::Minutes(15), apps[1].expires_in);
  EXPECT_EQ("none", apps[2].origin);
  EXPECT_EQ(WritePermission::kBlocked, apps[2].write);
}

TEST_F(AnttpAdminClientTest, Changes) {
  network_.AddResponse(kAppsUrl,
                       R"({"origin": "anttp://my-app", "write": "allowed"})");
  network_.AddResponse(kAppUrl,
                       R"({"origin": "anttp://my-app", "write": "undecided"})");
  AppFuture always, limited, blocked, removed;
  client_->AllowApp(kApp, std::nullopt, always.GetCallback());
  ASSERT_TRUE(always.Get().has_value());
  client_->AllowApp(kApp, base::Minutes(15), limited.GetCallback());
  ASSERT_TRUE(limited.Get().has_value());
  client_->BlockApp(kApp, blocked.GetCallback());
  ASSERT_TRUE(blocked.Get().has_value());
  client_->RemoveApp(kApp, removed.GetCallback());
  ASSERT_TRUE(removed.Get().has_value());

  ASSERT_EQ(4u, requests_.size());
  EXPECT_EQ("PUT", requests_[0].method);
  EXPECT_EQ(R"({"origin":"anttp://my-app","write":"allowed"})",
            network::GetUploadData(requests_[0]));
  EXPECT_EQ(
      R"({"expires_in":900,"origin":"anttp://my-app","write":"allowed"})",
      network::GetUploadData(requests_[1]));
  EXPECT_EQ(R"({"origin":"anttp://my-app","write":"blocked"})",
            network::GetUploadData(requests_[2]));
  EXPECT_EQ("DELETE", requests_[3].method);
  EXPECT_EQ(GURL(kAppUrl), requests_[3].url);
}

// AntTP writes a new token whenever it starts.
TEST_F(AnttpAdminClientTest, TokenIsReadEachTime) {
  network_.AddResponse(kAppUrl,
                       R"({"origin": "anttp://my-app", "write": "blocked"})");
  AppFuture first, second;
  client_->GetApp(kApp, first.GetCallback());
  ASSERT_TRUE(first.Wait());
  ASSERT_TRUE(base::WriteFile(token_file(), "new"));
  client_->GetApp(kApp, second.GetCallback());
  ASSERT_TRUE(second.Wait());
  EXPECT_EQ("Bearer secret", Authorization(0));
  EXPECT_EQ("Bearer new", Authorization(1));
}

TEST_F(AnttpAdminClientTest, NothingIsSentWithoutToken) {
  ASSERT_TRUE(base::DeleteFile(token_file()));
  AppFuture future;
  client_->GetApp(kApp, future.GetCallback());
  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(AdminError::Kind::kUnavailable, future.Get().error().kind);
  EXPECT_TRUE(requests_.empty());
}

// These would crash the browser if they were sent as a header.
TEST_F(AnttpAdminClientTest, InvalidTokenIsNotSent) {
  for (const std::string& invalid :
       {std::string("a\nb"), std::string("a\r\nb"), std::string("a\0b", 3)}) {
    ASSERT_TRUE(base::WriteFile(token_file(), invalid));
    AppFuture future;
    client_->GetApp(kApp, future.GetCallback());
    ASSERT_FALSE(future.Get().has_value());
    EXPECT_EQ(AdminError::Kind::kUnavailable, future.Get().error().kind);
  }
  EXPECT_TRUE(requests_.empty());
}

TEST_F(AnttpAdminClientTest, NotRunning) {
  network_.AddResponse(
      GURL(kAppUrl), network::mojom::URLResponseHead::New(), "",
      network::URLLoaderCompletionStatus(net::ERR_CONNECTION_REFUSED));
  AppFuture future;
  client_->GetApp(kApp, future.GetCallback());
  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(AdminError::Kind::kUnavailable, future.Get().error().kind);
}

TEST_F(AnttpAdminClientTest, Errors) {
  network_.AddResponse(kAppUrl, R"({"error": "wrong token"})",
                       net::HTTP_UNAUTHORIZED);
  network_.AddResponse(kAppsUrl, R"({"error": "not found"})",
                       net::HTTP_NOT_FOUND);
  AppFuture unauthorized, rejected;
  client_->GetApp(kApp, unauthorized.GetCallback());
  ASSERT_FALSE(unauthorized.Get().has_value());
  EXPECT_EQ(AdminError::Kind::kUnauthorized, unauthorized.Get().error().kind);
  client_->AllowApp(kApp, std::nullopt, rejected.GetCallback());
  ASSERT_FALSE(rejected.Get().has_value());
  EXPECT_EQ(AdminError::Kind::kRejected, rejected.Get().error().kind);
  EXPECT_EQ("not found", rejected.Get().error().message);
}

TEST_F(AnttpAdminClientTest, InvalidResponses) {
  for (const char* response :
       {"", "[]", "{}", R"({"origin": "anttp://my-app"})",
        R"({"origin": "anttp://my-app", "write": "maybe"})"}) {
    network_.AddResponse(kAppUrl, response);
    AppFuture future;
    client_->GetApp(kApp, future.GetCallback());
    EXPECT_FALSE(future.Get().has_value()) << response;
  }
}

TEST(AnttpAdminClientConfigTest, FromCommandLine) {
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  auto config = AnttpAdminClient::Config::FromCommandLine(command_line);
  EXPECT_EQ(18886, config.port);
  EXPECT_EQ("admin-token", config.token_file.BaseName().MaybeAsASCII());

  command_line.AppendSwitchASCII("anttp-admin-port", "1234");
  command_line.AppendSwitchASCII("anttp-admin-token-file", "other-token");
  config = AnttpAdminClient::Config::FromCommandLine(command_line);
  EXPECT_EQ(1234, config.port);
  EXPECT_EQ("other-token", config.token_file.MaybeAsASCII());

  for (const char* invalid : {"", "x", "0", "-1", "65536"}) {
    base::CommandLine other(base::CommandLine::NO_PROGRAM);
    other.AppendSwitchASCII("anttp-admin-port", invalid);
    EXPECT_EQ(18886, AnttpAdminClient::Config::FromCommandLine(other).port)
        << invalid;
  }
}

using ContactFuture = base::test::TestFuture<base::expected<Contact, AdminError>>;
using ContactsFuture =
    base::test::TestFuture<base::expected<ContactList, AdminError>>;
using RefreshedFuture =
    base::test::TestFuture<base::expected<RefreshedContacts, AdminError>>;

constexpr char kContactsUrl[] = "http://127.0.0.1:18886/contacts";
constexpr char kContactJson[] = R"({
  "identity": "aaaa",
  "nickname": "Alice",
  "state": "known",
  "notes": "Verified in person",
  "created": "2026-12-30T15:00:00Z",
  "updated": "2026-12-30T15:05:00Z",
  "public_key": "pub1234",
  "head": "bbbb",
  "key_status": "current",
  "claims": {"nickname": "alice-claimed", "website": "anttp://alice"},
  "resolved": "2026-12-30T15:06:00Z"
})";

TEST_F(AnttpAdminClientTest, ListAndWatchContacts) {
  network_.AddResponse(
      kContactsUrl,
      std::string(R"({"revision": 4, "contacts": [)") + kContactJson + "]}");
  ContactsFuture list_future;
  client_->ListContacts(list_future.GetCallback());
  ASSERT_TRUE(list_future.Get().has_value());
  EXPECT_EQ(4u, list_future.Get()->revision);
  ASSERT_EQ(1u, list_future.Get()->contacts.size());
  const Contact& c = list_future.Get()->contacts[0];
  EXPECT_EQ("aaaa", c.identity);
  EXPECT_EQ("Alice", c.nickname);
  EXPECT_EQ(ContactState::kKnown, c.state);
  EXPECT_EQ("Verified in person", c.notes);
  EXPECT_EQ("pub1234", c.public_key);
  EXPECT_EQ("bbbb", c.head);
  EXPECT_EQ(KeyStatus::kCurrent, c.key_status);
  EXPECT_EQ("alice-claimed", c.claims.at("nickname"));
  EXPECT_EQ("anttp://alice", c.claims.at("website"));

  constexpr char kWatchUrl[] = "http://127.0.0.1:18886/contacts?after=4";
  network_.AddResponse(kWatchUrl, R"({"revision": 5, "contacts": []})");
  ContactsFuture watch_future;
  auto cancel = client_->WatchContacts(4, watch_future.GetCallback());
  ASSERT_TRUE(watch_future.Get().has_value());
  EXPECT_EQ(5u, watch_future.Get()->revision);
  EXPECT_TRUE(watch_future.Get()->contacts.empty());
}

TEST_F(AnttpAdminClientTest, CancelWatchContacts) {
  bool called = false;
  {
    auto cancel = client_->WatchContacts(
        1, base::BindLambdaForTesting(
               [&](base::expected<ContactList, AdminError>) { called = true; }));
  }
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(called);
}

TEST_F(AnttpAdminClientTest, AddUpdateRemoveAndRefreshContact) {
  network_.AddResponse(kContactsUrl, kContactJson, net::HTTP_CREATED);
  NewContact add;
  add.address = "bbbb";
  add.nickname = "Alice";
  add.state = ContactState::kKnown;
  add.notes = "Verified in person";
  ContactFuture added;
  client_->AddContact(std::move(add), added.GetCallback());
  ASSERT_TRUE(added.Get().has_value());
  EXPECT_EQ("aaaa", added.Get()->identity);
  EXPECT_EQ("POST", requests_[0].method);
  EXPECT_EQ(
      R"({"address":"bbbb","nickname":"Alice","notes":"Verified in person","state":"known"})",
      network::GetUploadData(requests_[0]));

  network_.AddResponse(kContactsUrl, kContactJson, net::HTTP_OK);
  ContactUpdate update;
  update.identity = "aaaa";
  update.state = ContactState::kBlocked;
  update.notes = "";
  ContactFuture updated;
  client_->UpdateContact(std::move(update), updated.GetCallback());
  ASSERT_TRUE(updated.Get().has_value());
  EXPECT_EQ("PUT", requests_[1].method);
  EXPECT_EQ(R"({"identity":"aaaa","notes":"","state":"blocked"})",
            network::GetUploadData(requests_[1]));

  constexpr char kOneUrl[] = "http://127.0.0.1:18886/contacts?identity=aaaa";
  network_.AddResponse(kOneUrl, kContactJson, net::HTTP_OK);
  ContactFuture got, removed;
  client_->GetContact("aaaa", got.GetCallback());
  ASSERT_TRUE(got.Get().has_value());
  client_->RemoveContact("aaaa", removed.GetCallback());
  ASSERT_TRUE(removed.Get().has_value());
  EXPECT_EQ("GET", requests_[2].method);
  EXPECT_EQ("DELETE", requests_[3].method);

  constexpr char kRefreshOneUrl[] =
      "http://127.0.0.1:18886/contacts/refresh?identity=aaaa";
  network_.AddResponse(kRefreshOneUrl, kContactJson, net::HTTP_OK);
  ContactFuture refreshed_one;
  client_->RefreshContact("aaaa", refreshed_one.GetCallback());
  ASSERT_TRUE(refreshed_one.Get().has_value());
  EXPECT_EQ("POST", requests_[4].method);

  constexpr char kRefreshAllUrl[] = "http://127.0.0.1:18886/contacts/refresh";
  network_.AddResponse(
      kRefreshAllUrl,
      std::string(R"({"revision": 6, "contacts": [)") + kContactJson +
          R"(], "failed": [{"identity": "cccc", "error": "offline"}]})");
  RefreshedFuture refreshed_all;
  client_->RefreshAllContacts(refreshed_all.GetCallback());
  ASSERT_TRUE(refreshed_all.Get().has_value());
  EXPECT_EQ(6u, refreshed_all.Get()->list.revision);
  ASSERT_EQ(1u, refreshed_all.Get()->failed.size());
  EXPECT_EQ("cccc", refreshed_all.Get()->failed[0].identity);
  EXPECT_EQ("offline", refreshed_all.Get()->failed[0].error);
}

TEST_F(AnttpAdminClientTest, AddContactConflictIncludesIdentity) {
  network_.AddResponse(
      kContactsUrl,
      R"({"error": "[aaaa] is already a contact", "identity": "aaaa"})",
      net::HTTP_CONFLICT);
  NewContact add;
  add.address = "bbbb";
  add.nickname = "Alice";
  ContactFuture added;
  client_->AddContact(std::move(add), added.GetCallback());
  ASSERT_FALSE(added.Get().has_value());
  EXPECT_EQ(AdminError::Kind::kRejected, added.Get().error().kind);
  EXPECT_EQ("[aaaa] is already a contact", added.Get().error().message);
  EXPECT_EQ("aaaa", added.Get().error().conflict_identity);
}

TEST_F(AnttpAdminClientTest, ParsesMillisecondTimestampsAndRejectsBadRevision) {
  network_.AddResponse(
      kContactsUrl,
      R"({"revision": 1, "contacts": [{
        "identity": "aaaa",
        "nickname": "Alice",
        "state": "known",
        "created": "2026-12-30T15:00:00.123Z",
        "updated": "2026-12-30T15:05:00.456Z",
        "public_key": "pub1234",
        "head": "aaaa",
        "key_status": "current",
        "claims": {},
        "resolved": "2026-12-30T15:06:00.789Z"
      }]})");
  ContactsFuture ok_future;
  client_->ListContacts(ok_future.GetCallback());
  ASSERT_TRUE(ok_future.Get().has_value());
  ASSERT_EQ(1u, ok_future.Get()->contacts.size());
  EXPECT_GT(ok_future.Get()->contacts[0].updated,
            ok_future.Get()->contacts[0].created);

  for (const char* bad :
       {R"({"revision": 1.5, "contacts": []})",
        R"({"revision": -1, "contacts": []})"}) {
    network_.AddResponse(kContactsUrl, bad);
    ContactsFuture bad_future;
    client_->ListContacts(bad_future.GetCallback());
    EXPECT_FALSE(bad_future.Get().has_value()) << bad;
  }
}

}  // namespace
}  // namespace anttp
