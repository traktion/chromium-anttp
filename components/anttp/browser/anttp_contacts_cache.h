// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ANTTP_BROWSER_ANTTP_CONTACTS_CACHE_H_
#define COMPONENTS_ANTTP_BROWSER_ANTTP_CONTACTS_CACHE_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/expected.h"
#include "components/anttp/browser/anttp_admin.h"

namespace anttp {

// Keeps a profile's contacts in memory in the browser process, loaded at
// startup and kept up to date via AntTP's long-poll watch endpoint.
//
// Synchronous lookups let later features compare response signers with known
// and blocked contacts without an admin request per load, and observers (such
// as open chrome://contacts tabs) are notified whenever the list or connection
// state changes.
class AnttpContactsCache {
 public:
  enum class Status {
    kLoading,
    kConnected,
    kUnavailable,
    kUnauthorized,
    kError,
  };

  class Observer : public base::CheckedObserver {
   public:
    virtual void OnContactsChanged() = 0;
  };

  explicit AnttpContactsCache(
      AnttpAdmin& admin,
      base::TimeDelta initial_retry_delay = base::Seconds(1),
      base::TimeDelta max_retry_delay = base::Seconds(10));
  AnttpContactsCache(const AnttpContactsCache&) = delete;
  AnttpContactsCache& operator=(const AnttpContactsCache&) = delete;
  ~AnttpContactsCache();

  // Starts loading and watching contacts. Safe to call more than once.
  void Start();

  // If currently waiting to reconnect after an error, retries immediately.
  void RetryNow();

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  Status status() const { return status_; }
  const std::string& error_message() const { return error_message_; }
  uint64_t revision() const { return revision_; }
  const std::vector<Contact>& contacts() const { return contacts_; }

  // Looks up a contact by its canonical D0 identity address (case-insensitive).
  // Returns nullptr if not in the list.
  const Contact* FindByIdentity(std::string_view identity) const;

  // Applies a newer contact list immediately (for example from RefreshAll),
  // notifying observers if the revision or connection state changed.
  void ApplyContactList(ContactList list);

 private:
  void FetchList();
  void OnListResponse(base::expected<ContactList, AdminError> result);
  void StartWatch();
  void OnWatchResponse(base::expected<ContactList, AdminError> result);
  void HandleError(const AdminError& error);
  void UpdateContacts(ContactList list);
  void NotifyObservers();

  const raw_ref<AnttpAdmin> admin_;
  const base::TimeDelta initial_retry_delay_;
  const base::TimeDelta max_retry_delay_;

  bool started_ = false;
  bool list_in_flight_ = false;
  Status status_ = Status::kLoading;
  std::string error_message_;
  uint64_t revision_ = 0;
  std::vector<Contact> contacts_;
  // Lowercase D0 identity -> index in `contacts_`.
  std::unordered_map<std::string, size_t> index_;

  base::ScopedClosureRunner watch_runner_;
  base::TimeDelta retry_delay_;
  base::OneShotTimer retry_timer_;
  base::ObserverList<Observer> observers_;
  base::WeakPtrFactory<AnttpContactsCache> weak_factory_{this};
};

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_BROWSER_ANTTP_CONTACTS_CACHE_H_
