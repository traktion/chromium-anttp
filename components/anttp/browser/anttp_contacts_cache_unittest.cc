// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/anttp_contacts_cache.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace anttp {
namespace {

Contact MakeContact(std::string identity,
                    std::optional<std::string> nickname,
                    ContactState state = ContactState::kKnown) {
  Contact c;
  c.identity = std::move(identity);
  c.nickname = std::move(nickname);
  c.state = state;
  c.public_key = "pub-" + c.identity;
  c.head = c.identity;
  c.key_status = KeyStatus::kCurrent;
  c.created = base::Time::FromSecondsSinceUnixEpoch(1000);
  c.updated = base::Time::FromSecondsSinceUnixEpoch(1000);
  c.resolved = base::Time::FromSecondsSinceUnixEpoch(1000);
  return c;
}

class FakeAdmin : public AnttpAdmin {
 public:
  void ListApps(AppsCallback) override {}
  void GetApp(const std::string&, AppCallback) override {}
  void AllowApp(const std::string&,
                std::optional<base::TimeDelta>,
                AppCallback) override {}
  void BlockApp(const std::string&, AppCallback) override {}
  void RemoveApp(const std::string&, AppCallback) override {}

  void ListContacts(ContactsCallback callback) override {
    ++list_calls;
    pending_list = std::move(callback);
  }

  base::ScopedClosureRunner WatchContacts(uint64_t after_revision,
                                          ContactsCallback callback) override {
    ++watch_calls;
    last_watch_revision = after_revision;
    pending_watch = std::move(callback);
    return base::ScopedClosureRunner(base::BindOnce(
        [](FakeAdmin* self) {
          ++self->watch_cancels;
          self->pending_watch.Reset();
        },
        base::Unretained(this)));
  }

  void GetContact(const std::string&, ContactCallback) override {}
  void AddContact(NewContact, ContactCallback) override {}
  void UpdateContact(ContactUpdate, ContactCallback) override {}
  void RemoveContact(const std::string&, ContactCallback) override {}
  void RefreshContact(const std::string&, ContactCallback) override {}
  void RefreshAllContacts(RefreshedContactsCallback) override {}

  void CompleteList(base::expected<ContactList, AdminError> result) {
    ASSERT_TRUE(pending_list);
    std::move(pending_list).Run(std::move(result));
  }

  void CompleteWatch(base::expected<ContactList, AdminError> result) {
    ASSERT_TRUE(pending_watch);
    std::move(pending_watch).Run(std::move(result));
  }

  int list_calls = 0;
  int watch_calls = 0;
  int watch_cancels = 0;
  uint64_t last_watch_revision = 0;
  ContactsCallback pending_list;
  ContactsCallback pending_watch;
};

class CountingObserver : public AnttpContactsCache::Observer {
 public:
  void OnContactsChanged() override { ++notifications; }
  int notifications = 0;
};

class AnttpContactsCacheTest : public testing::Test {
 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  FakeAdmin admin_;
};

TEST_F(AnttpContactsCacheTest, LoadsWatchesAndFindsContacts) {
  AnttpContactsCache cache(admin_, base::Seconds(1), base::Seconds(4));
  CountingObserver obs1, obs2;
  cache.AddObserver(&obs1);
  cache.AddObserver(&obs2);

  cache.Start();
  cache.Start();  // Idempotent.
  EXPECT_EQ(1, admin_.list_calls);
  EXPECT_EQ(AnttpContactsCache::Status::kLoading, cache.status());

  ContactList initial;
  initial.revision = 2;
  initial.contacts.push_back(MakeContact("aabbcc", "Alice"));
  admin_.CompleteList(std::move(initial));

  EXPECT_EQ(AnttpContactsCache::Status::kConnected, cache.status());
  EXPECT_EQ(2u, cache.revision());
  EXPECT_EQ(1, obs1.notifications);
  EXPECT_EQ(1, obs2.notifications);
  ASSERT_NE(nullptr, cache.FindByIdentity("AABBCC"));
  EXPECT_EQ("Alice", cache.FindByIdentity("aabbcc")->nickname);
  EXPECT_EQ(nullptr, cache.FindByIdentity("missing"));
  EXPECT_EQ(1, admin_.watch_calls);
  EXPECT_EQ(2u, admin_.last_watch_revision);

  // Watch timeout returning the same revision does not notify observers again.
  ContactList unchanged;
  unchanged.revision = 2;
  unchanged.contacts.push_back(MakeContact("aabbcc", "Alice"));
  admin_.CompleteWatch(std::move(unchanged));
  EXPECT_EQ(1, obs1.notifications);
  EXPECT_EQ(2, admin_.watch_calls);

  // Watch returning a newer revision updates the cache and notifies observers.
  ContactList updated;
  updated.revision = 3;
  updated.contacts.push_back(MakeContact("aabbcc", "Alice"));
  updated.contacts.push_back(
      MakeContact("ddeeff", "Bob", ContactState::kBlocked));
  admin_.CompleteWatch(std::move(updated));
  EXPECT_EQ(3u, cache.revision());
  EXPECT_EQ(2, obs1.notifications);
  EXPECT_EQ(2, obs2.notifications);
  ASSERT_NE(nullptr, cache.FindByIdentity("ddeeff"));
  EXPECT_EQ(ContactState::kBlocked, cache.FindByIdentity("ddeeff")->state);
  EXPECT_EQ(3u, admin_.last_watch_revision);

  cache.RemoveObserver(&obs1);
  cache.RemoveObserver(&obs2);
}

TEST_F(AnttpContactsCacheTest, BacksOffAndReconnectsWhenUnavailable) {
  AnttpContactsCache cache(admin_, base::Seconds(1), base::Seconds(4));
  CountingObserver obs;
  cache.AddObserver(&obs);

  cache.Start();
  admin_.CompleteList(
      base::unexpected(AdminError(AdminError::Kind::kUnavailable, "")));
  EXPECT_EQ(AnttpContactsCache::Status::kUnavailable, cache.status());
  EXPECT_FALSE(cache.error_message().empty());
  EXPECT_EQ(1, obs.notifications);

  // Retries after 1s, then backs off to 2s.
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(2, admin_.list_calls);
  admin_.CompleteList(
      base::unexpected(AdminError(AdminError::Kind::kUnavailable, "")));
  // Same error does not spuriously re-notify.
  EXPECT_EQ(1, obs.notifications);

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(2, admin_.list_calls);
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(3, admin_.list_calls);

  // AntTP comes back.
  ContactList list;
  list.revision = 1;
  list.contacts.push_back(MakeContact("1122", "Carol"));
  admin_.CompleteList(std::move(list));
  EXPECT_EQ(AnttpContactsCache::Status::kConnected, cache.status());
  EXPECT_TRUE(cache.error_message().empty());
  EXPECT_EQ(2, obs.notifications);
  EXPECT_EQ(1, admin_.watch_calls);

  cache.RemoveObserver(&obs);
}

TEST_F(AnttpContactsCacheTest, RetryNowBypassesBackoffAndDestructorCancelsWatch) {
  {
    AnttpContactsCache cache(admin_, base::Seconds(5), base::Seconds(10));
    cache.Start();
    admin_.CompleteList(
        base::unexpected(AdminError(AdminError::Kind::kUnauthorized, "")));
    EXPECT_EQ(AnttpContactsCache::Status::kUnauthorized, cache.status());

    cache.RetryNow();
    EXPECT_EQ(2, admin_.list_calls);
    ContactList list;
    list.revision = 1;
    admin_.CompleteList(std::move(list));
    EXPECT_EQ(1, admin_.watch_calls);
  }
  EXPECT_EQ(1, admin_.watch_cancels);
}

TEST_F(AnttpContactsCacheTest, ApplyContactListRestartsWatchAtNewRevision) {
  AnttpContactsCache cache(admin_, base::Seconds(1), base::Seconds(4));
  CountingObserver obs;
  cache.AddObserver(&obs);

  cache.Start();
  ContactList initial;
  initial.revision = 5;
  initial.contacts.push_back(MakeContact("aaaa", "Alice"));
  admin_.CompleteList(std::move(initial));
  EXPECT_EQ(1, admin_.watch_calls);
  EXPECT_EQ(5u, admin_.last_watch_revision);

  // Applying a newer list cancels the in-flight watch at revision 5 and starts
  // a fresh watch at revision 7.
  ContactList refreshed;
  refreshed.revision = 7;
  refreshed.contacts.push_back(MakeContact("aaaa", "Alice"));
  refreshed.contacts.push_back(MakeContact("bbbb", "Bob"));
  cache.ApplyContactList(std::move(refreshed));
  EXPECT_EQ(7u, cache.revision());
  EXPECT_EQ(1, admin_.watch_cancels);
  EXPECT_EQ(2, admin_.watch_calls);
  EXPECT_EQ(7u, admin_.last_watch_revision);
  EXPECT_EQ(2, obs.notifications);

  // Older or equal revisions are ignored.
  ContactList stale;
  stale.revision = 6;
  cache.ApplyContactList(std::move(stale));
  EXPECT_EQ(7u, cache.revision());
  EXPECT_EQ(2, admin_.watch_calls);
  EXPECT_EQ(2, obs.notifications);

  cache.RemoveObserver(&obs);
}

}  // namespace
}  // namespace anttp
