// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/common/anttp_schemes.h"

#include "components/anttp/common/anttp_constants.h"
#include "net/cookies/cookie_monster.h"
#include "url/url_util.h"

namespace anttp {

void RegisterSchemes(content::ContentClient::Schemes* schemes) {
  // Registered directly rather than through `schemes->standard_schemes`,
  // which would register it without ports (url::SCHEME_WITH_HOST).
  url::AddStandardScheme(kAnttpScheme,
                         url::SCHEME_WITH_HOST_PORT_AND_USER_INFORMATION);
  url::AddReferrerScheme(kAnttpScheme,
                         url::SCHEME_WITH_HOST_PORT_AND_USER_INFORMATION);
  url::AddWebStorageScheme(kAnttpScheme);
  // So document.cookie and the cookie store APIs work on anttp:// pages. This
  // runs in every process, including the network service.
  net::CookieMonster::AddDefaultCookieableScheme(kAnttpScheme);

  // Treated as secure: traffic only goes to a local AntTP, and Autonomi
  // content is content-addressed.
  schemes->secure_schemes.push_back(kAnttpScheme);
  schemes->cors_enabled_schemes.push_back(kAnttpScheme);
  schemes->service_worker_schemes.push_back(kAnttpScheme);
  schemes->savable_schemes.push_back(kAnttpScheme);
}

}  // namespace anttp
