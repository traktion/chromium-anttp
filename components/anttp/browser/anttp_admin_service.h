// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ANTTP_BROWSER_ANTTP_ADMIN_SERVICE_H_
#define COMPONENTS_ANTTP_BROWSER_ANTTP_ADMIN_SERVICE_H_

#include <memory>

#include "base/supports_user_data.h"
#include "components/anttp/browser/anttp_admin.h"
#include "components/anttp/browser/anttp_contacts_cache.h"
#include "components/anttp/browser/anttp_write_prompter.h"

namespace content {
class BrowserContext;
}  // namespace content

namespace anttp {

// A profile's connection to AntTP's admin API, and what uses it. It is only for
// the browser process and its own pages.
class AnttpAdminService : public base::SupportsUserData::Data {
 public:
  static AnttpAdminService& GetOrCreate(content::BrowserContext* context);

  explicit AnttpAdminService(std::unique_ptr<AnttpAdmin> admin);
  AnttpAdminService(const AnttpAdminService&) = delete;
  AnttpAdminService& operator=(const AnttpAdminService&) = delete;
  ~AnttpAdminService() override;

  AnttpAdmin& admin() { return *admin_; }
  AnttpWritePrompter& prompter() { return prompter_; }
  AnttpContactsCache& contacts() { return contacts_; }

 private:
  const std::unique_ptr<AnttpAdmin> admin_;
  AnttpWritePrompter prompter_{*admin_};
  AnttpContactsCache contacts_{*admin_};
};

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_BROWSER_ANTTP_ADMIN_SERVICE_H_
