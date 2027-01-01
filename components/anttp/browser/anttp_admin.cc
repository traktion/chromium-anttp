// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/anttp_admin.h"

#include <utility>

#include "url/gurl.h"

namespace anttp {

bool IsSharedOrigin(std::string_view origin) {
  const GURL url(origin);
  return url.host() == "localhost" || url.HostIsIPAddress();
}

AppSettings::AppSettings() = default;
AppSettings::AppSettings(const AppSettings&) = default;
AppSettings& AppSettings::operator=(const AppSettings&) = default;
AppSettings::~AppSettings() = default;

Contact::Contact() = default;
Contact::Contact(const Contact&) = default;
Contact& Contact::operator=(const Contact&) = default;
Contact::Contact(Contact&&) noexcept = default;
Contact& Contact::operator=(Contact&&) noexcept = default;
Contact::~Contact() = default;

ContactList::ContactList() = default;
ContactList::ContactList(const ContactList&) = default;
ContactList& ContactList::operator=(const ContactList&) = default;
ContactList::ContactList(ContactList&&) noexcept = default;
ContactList& ContactList::operator=(ContactList&&) noexcept = default;
ContactList::~ContactList() = default;

NewContact::NewContact() = default;
NewContact::NewContact(const NewContact&) = default;
NewContact& NewContact::operator=(const NewContact&) = default;
NewContact::NewContact(NewContact&&) noexcept = default;
NewContact& NewContact::operator=(NewContact&&) noexcept = default;
NewContact::~NewContact() = default;

ContactUpdate::ContactUpdate() = default;
ContactUpdate::ContactUpdate(const ContactUpdate&) = default;
ContactUpdate& ContactUpdate::operator=(const ContactUpdate&) = default;
ContactUpdate::ContactUpdate(ContactUpdate&&) noexcept = default;
ContactUpdate& ContactUpdate::operator=(ContactUpdate&&) noexcept = default;
ContactUpdate::~ContactUpdate() = default;

RefreshedContacts::RefreshedContacts() = default;
RefreshedContacts::RefreshedContacts(const RefreshedContacts&) = default;
RefreshedContacts& RefreshedContacts::operator=(const RefreshedContacts&) =
    default;
RefreshedContacts::RefreshedContacts(RefreshedContacts&&) noexcept = default;
RefreshedContacts& RefreshedContacts::operator=(RefreshedContacts&&) noexcept =
    default;
RefreshedContacts::~RefreshedContacts() = default;

AdminError::AdminError() = default;
AdminError::AdminError(Kind kind,
                       std::string message,
                       std::optional<std::string> conflict_identity)
    : kind(kind),
      message(std::move(message)),
      conflict_identity(std::move(conflict_identity)) {}
AdminError::AdminError(const AdminError&) = default;
AdminError& AdminError::operator=(const AdminError&) = default;
AdminError::AdminError(AdminError&&) noexcept = default;
AdminError& AdminError::operator=(AdminError&&) noexcept = default;
AdminError::~AdminError() = default;

}  // namespace anttp
