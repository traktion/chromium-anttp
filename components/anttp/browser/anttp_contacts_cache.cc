// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/anttp_contacts_cache.h"

#include <algorithm>
#include <utility>

#include "base/functional/bind.h"
#include "base/strings/string_util.h"

namespace anttp {

namespace {

std::string ErrorText(const AdminError& error) {
  switch (error.kind) {
    case AdminError::Kind::kUnavailable:
      return "Can't reach AntTP. Check that it is running — this page will "
             "reconnect automatically.";
    case AdminError::Kind::kUnauthorized:
      return "AntTP didn't accept the browser's admin token. Check that they "
             "use the same token file.";
    case AdminError::Kind::kRejected:
      return error.message.empty() ? "AntTP couldn't load contacts."
                                   : "AntTP's reason: " + error.message;
  }
}

AnttpContactsCache::Status ErrorStatus(const AdminError& error) {
  switch (error.kind) {
    case AdminError::Kind::kUnavailable:
      return AnttpContactsCache::Status::kUnavailable;
    case AdminError::Kind::kUnauthorized:
      return AnttpContactsCache::Status::kUnauthorized;
    case AdminError::Kind::kRejected:
      return AnttpContactsCache::Status::kError;
  }
}

}  // namespace

AnttpContactsCache::AnttpContactsCache(AnttpAdmin& admin,
                                       base::TimeDelta initial_retry_delay,
                                       base::TimeDelta max_retry_delay)
    : admin_(admin),
      initial_retry_delay_(initial_retry_delay),
      max_retry_delay_(max_retry_delay),
      retry_delay_(initial_retry_delay) {}

AnttpContactsCache::~AnttpContactsCache() = default;

void AnttpContactsCache::Start() {
  if (started_) {
    return;
  }
  started_ = true;
  FetchList();
}

void AnttpContactsCache::RetryNow() {
  if (!started_) {
    Start();
    return;
  }
  if (status_ == Status::kConnected || list_in_flight_) {
    return;
  }
  retry_timer_.Stop();
  retry_delay_ = initial_retry_delay_;
  FetchList();
}

void AnttpContactsCache::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void AnttpContactsCache::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

const Contact* AnttpContactsCache::FindByIdentity(
    std::string_view identity) const {
  auto it = index_.find(base::ToLowerASCII(identity));
  if (it == index_.end()) {
    return nullptr;
  }
  return &contacts_[it->second];
}

void AnttpContactsCache::ApplyContactList(ContactList list) {
  if (status_ == Status::kConnected && list.revision <= revision_) {
    return;
  }
  UpdateContacts(std::move(list));
  NotifyObservers();
  if (started_ && !list_in_flight_) {
    retry_timer_.Stop();
    // Restart the watch at the new revision so an older in-flight watch
    // cannot return an intermediate revision and overwrite this snapshot.
    StartWatch();
  }
}

void AnttpContactsCache::FetchList() {
  watch_runner_.ReplaceClosure(base::DoNothing());
  retry_timer_.Stop();
  list_in_flight_ = true;
  admin_->ListContacts(base::BindOnce(&AnttpContactsCache::OnListResponse,
                                      weak_factory_.GetWeakPtr()));
}

void AnttpContactsCache::OnListResponse(
    base::expected<ContactList, AdminError> result) {
  list_in_flight_ = false;
  if (!result.has_value()) {
    HandleError(result.error());
    return;
  }
  retry_delay_ = initial_retry_delay_;
  UpdateContacts(std::move(*result));
  NotifyObservers();
  StartWatch();
}

void AnttpContactsCache::StartWatch() {
  watch_runner_ = admin_->WatchContacts(
      revision_, base::BindOnce(&AnttpContactsCache::OnWatchResponse,
                                weak_factory_.GetWeakPtr()));
}

void AnttpContactsCache::OnWatchResponse(
    base::expected<ContactList, AdminError> result) {
  // Release the finished watch handle before starting the next one.
  watch_runner_.ReplaceClosure(base::DoNothing());
  if (!result.has_value()) {
    HandleError(result.error());
    return;
  }
  retry_delay_ = initial_retry_delay_;
  const bool changed =
      status_ != Status::kConnected || result->revision != revision_;
  if (changed) {
    UpdateContacts(std::move(*result));
    NotifyObservers();
  }
  StartWatch();
}

void AnttpContactsCache::HandleError(const AdminError& error) {
  const Status next_status = ErrorStatus(error);
  const std::string next_error = ErrorText(error);
  const bool changed = status_ != next_status || error_message_ != next_error;
  status_ = next_status;
  error_message_ = next_error;
  if (changed) {
    NotifyObservers();
  }
  retry_timer_.Start(FROM_HERE, retry_delay_,
                     base::BindOnce(&AnttpContactsCache::FetchList,
                                    weak_factory_.GetWeakPtr()));
  retry_delay_ = std::min(retry_delay_ * 2, max_retry_delay_);
}

void AnttpContactsCache::UpdateContacts(ContactList list) {
  status_ = Status::kConnected;
  error_message_.clear();
  revision_ = list.revision;
  contacts_ = std::move(list.contacts);
  index_.clear();
  index_.reserve(contacts_.size());
  for (size_t i = 0; i < contacts_.size(); ++i) {
    index_.emplace(base::ToLowerASCII(contacts_[i].identity), i);
  }
}

void AnttpContactsCache::NotifyObservers() {
  for (Observer& observer : observers_) {
    observer.OnContactsChanged();
  }
}

}  // namespace anttp
