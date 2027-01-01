// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ANTTP_BROWSER_ANTTP_ADMIN_H_
#define COMPONENTS_ANTTP_BROWSER_ANTTP_ADMIN_H_

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/time/time.h"
#include "base/types/expected.h"

namespace anttp {

// How long an app is allowed for, unless it is allowed for good.
inline constexpr base::TimeDelta kLimitedPermission = base::Minutes(15);

// Whether AntTP serves many apps from this origin, by path: localhost and IP
// addresses. Must match App::is_shared() in AntTP, which refuses to allow
// these for good.
bool IsSharedOrigin(std::string_view origin);

enum class WritePermission { kUndecided, kAllowed, kBlocked };

// An app, and what the user decided about it.
struct AppSettings {
  AppSettings();
  AppSettings(const AppSettings&);
  AppSettings& operator=(const AppSettings&);
  ~AppSettings();

  // anttp://<host>, or "none" for clients that send no Origin, e.g. curl.
  std::string origin;
  WritePermission write = WritePermission::kUndecided;
  // The address the app's name led to when it was allowed.
  std::optional<std::string> content;
  // Set if the app is only allowed for a limited time.
  std::optional<base::TimeDelta> expires_in;
};

// What the user decided about an identity. One that isn't in the list is
// unknown.
enum class ContactState { kKnown, kBlocked };

// Whether the key of the contact's head document is still trusted.
enum class KeyStatus { kCurrent, kSuperseded, kCompromised, kUnresolved };

// An identity in AntTP's private contacts list.
struct Contact {
  Contact();
  Contact(const Contact&);
  Contact& operator=(const Contact&);
  Contact(Contact&&) noexcept;
  Contact& operator=(Contact&&) noexcept;
  ~Contact();

  // Address of the first document of the identity (D0).
  std::string identity;
  // The user's own name for it. Only a blocked contact may be without one.
  std::optional<std::string> nickname;
  ContactState state = ContactState::kKnown;
  std::optional<std::string> notes;
  base::Time created;
  base::Time updated;
  // Cached details last resolved from the network.
  std::string public_key;
  std::string head;
  KeyStatus key_status = KeyStatus::kUnresolved;
  // Untrusted self-asserted claims from the identity document.
  std::map<std::string, std::string> claims;
  base::Time resolved;
};

// Every contact, and a revision number that changes whenever any of them does.
struct ContactList {
  ContactList();
  ContactList(const ContactList&);
  ContactList& operator=(const ContactList&);
  ContactList(ContactList&&) noexcept;
  ContactList& operator=(ContactList&&) noexcept;
  ~ContactList();

  uint64_t revision = 0;
  std::vector<Contact> contacts;
};

// Input to add a new contact. `address` may be any document in the identity's
// chain; AntTP resolves and stores its first document (D0).
struct NewContact {
  NewContact();
  NewContact(const NewContact&);
  NewContact& operator=(const NewContact&);
  NewContact(NewContact&&) noexcept;
  NewContact& operator=(NewContact&&) noexcept;
  ~NewContact();

  std::string address;
  std::optional<std::string> nickname;
  ContactState state = ContactState::kKnown;
  std::optional<std::string> notes;
};

// Partial update to an existing contact. Fields that are nullopt stay as they
// are; an empty string for `notes` clears them.
struct ContactUpdate {
  ContactUpdate();
  ContactUpdate(const ContactUpdate&);
  ContactUpdate& operator=(const ContactUpdate&);
  ContactUpdate(ContactUpdate&&) noexcept;
  ContactUpdate& operator=(ContactUpdate&&) noexcept;
  ~ContactUpdate();

  std::string identity;
  std::optional<std::string> nickname;
  std::optional<ContactState> state;
  std::optional<std::string> notes;
};

// A contact whose refresh failed while refreshing all contacts.
struct FailedRefresh {
  std::string identity;
  std::string error;
};

// Result of refreshing every contact.
struct RefreshedContacts {
  RefreshedContacts();
  RefreshedContacts(const RefreshedContacts&);
  RefreshedContacts& operator=(const RefreshedContacts&);
  RefreshedContacts(RefreshedContacts&&) noexcept;
  RefreshedContacts& operator=(RefreshedContacts&&) noexcept;
  ~RefreshedContacts();

  ContactList list;
  std::vector<FailedRefresh> failed;
};

struct AdminError {
  enum class Kind {
    // AntTP isn't running, or runs without the requested feature.
    kUnavailable,
    // The token is missing or wrong.
    kUnauthorized,
    // AntTP answered, but didn't do it, e.g. as the app's name leads nowhere.
    kRejected,
  };
  AdminError();
  AdminError(Kind kind,
             std::string message,
             std::optional<std::string> conflict_identity = std::nullopt);
  AdminError(const AdminError&);
  AdminError& operator=(const AdminError&);
  AdminError(AdminError&&) noexcept;
  AdminError& operator=(AdminError&&) noexcept;
  ~AdminError();

  Kind kind = Kind::kUnavailable;
  // AntTP's reason, if it gave one. Untrusted text.
  std::string message;
  // Set on 409 Conflict when adding an identity that is already a contact.
  std::optional<std::string> conflict_identity;
};

// AntTP's private admin API, which chooses which apps may write and manages
// contacts. Only for use in the browser process: a page or an app must never
// reach it. An embedded AntTP can implement this with direct calls.
class AnttpAdmin {
 public:
  using AppCallback =
      base::OnceCallback<void(base::expected<AppSettings, AdminError>)>;
  using AppsCallback = base::OnceCallback<void(
      base::expected<std::vector<AppSettings>, AdminError>)>;
  using ContactCallback =
      base::OnceCallback<void(base::expected<Contact, AdminError>)>;
  using ContactsCallback =
      base::OnceCallback<void(base::expected<ContactList, AdminError>)>;
  using RefreshedContactsCallback =
      base::OnceCallback<void(base::expected<RefreshedContacts, AdminError>)>;

  virtual ~AnttpAdmin() = default;

  // Every app that is allowed or blocked.
  virtual void ListApps(AppsCallback callback) = 0;
  // One app, which is undecided if AntTP doesn't know it.
  virtual void GetApp(const std::string& origin, AppCallback callback) = 0;
  // `expires_in` is required to allow an app on localhost or an IP address.
  virtual void AllowApp(const std::string& origin,
                        std::optional<base::TimeDelta> expires_in,
                        AppCallback callback) = 0;
  virtual void BlockApp(const std::string& origin, AppCallback callback) = 0;
  // Makes the app undecided again.
  virtual void RemoveApp(const std::string& origin, AppCallback callback) = 0;

  // Contacts:
  virtual void ListContacts(ContactsCallback callback) = 0;
  // Waits until the contact list's revision differs from `after_revision`, or
  // until AntTP's long-poll timeout expires. Destroying the returned runner
  // cancels the in-flight request without invoking `callback`.
  virtual base::ScopedClosureRunner WatchContacts(
      uint64_t after_revision,
      ContactsCallback callback) = 0;
  virtual void GetContact(const std::string& identity,
                          ContactCallback callback) = 0;
  virtual void AddContact(NewContact contact, ContactCallback callback) = 0;
  virtual void UpdateContact(ContactUpdate update,
                             ContactCallback callback) = 0;
  virtual void RemoveContact(const std::string& identity,
                             ContactCallback callback) = 0;
  virtual void RefreshContact(const std::string& identity,
                              ContactCallback callback) = 0;
  virtual void RefreshAllContacts(RefreshedContactsCallback callback) = 0;
};

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_BROWSER_ANTTP_ADMIN_H_
