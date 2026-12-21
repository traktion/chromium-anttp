// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/common/anttp_schemes.h"

#include "components/anttp/common/anttp_constants.h"
#include "net/cookies/cookie_monster.h"
#include "url/url_util.h"

namespace anttp {

void RegisterSchemes(content::ContentClient::Schemes* schemes) {
  // Host only (url::SCHEME_WITH_HOST): AntTP addresses content, not network
  // endpoints, so URL parsing drops any port or user info, as in
  // anttp://host:8080/ -> anttp://host/. Every process parses anttp URLs the
  // same way, so a port can't reach the proxy.
  schemes->standard_schemes.push_back(kAnttpScheme);
  schemes->referrer_schemes.push_back(kAnttpScheme);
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
