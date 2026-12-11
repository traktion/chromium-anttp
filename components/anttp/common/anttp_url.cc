// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/common/anttp_url.h"

#include "components/anttp/common/anttp_constants.h"
#include "net/base/url_util.h"
#include "net/cookies/site_for_cookies.h"
#include "url/url_constants.h"

namespace anttp {

namespace {

GURL ReplaceScheme(const GURL& url, std::string_view scheme) {
  GURL::Replacements replacements;
  replacements.SetSchemeStr(scheme);
  return url.ReplaceComponents(replacements);
}

}  // namespace

bool IsAnttpURL(const GURL& url) {
  return url.SchemeIs(kAnttpScheme);
}

GURL ToTransportURL(const GURL& url) {
  return IsAnttpURL(url) ? ReplaceScheme(url, url::kHttpScheme) : url;
}

GURL ToAnttpURL(const GURL& url) {
  return url.SchemeIsHTTPOrHTTPS() ? ReplaceScheme(url, kAnttpScheme) : url;
}

bool ShouldRedirectToAnttp(const GURL& url) {
  if (!url.SchemeIsHTTPOrHTTPS()) {
    return false;
  }
  return !(url.SchemeIs(url::kHttpScheme) && net::IsLocalhost(url));
}

url::Origin ToTransportOrigin(const url::Origin& origin) {
  if (origin.opaque() || origin.scheme() != kAnttpScheme) {
    return origin;
  }
  return url::Origin::Create(ToTransportURL(origin.GetURL()));
}

std::optional<url::Origin> ToTransportOrigin(
    const std::optional<url::Origin>& origin) {
  if (!origin) {
    return std::nullopt;
  }
  return ToTransportOrigin(*origin);
}

net::SiteForCookies ToTransportSiteForCookies(const net::SiteForCookies& site) {
  if (site.IsNull() || site.scheme() != kAnttpScheme) {
    return site;
  }
  return net::SiteForCookies::FromUrl(ToTransportURL(site.RepresentativeUrl()));
}

net::SiteForCookies ToAnttpSiteForCookies(const net::SiteForCookies& site) {
  if (site.IsNull() || (site.scheme() != url::kHttpScheme &&
                        site.scheme() != url::kHttpsScheme)) {
    return site;
  }
  return net::SiteForCookies::FromUrl(ToAnttpURL(site.RepresentativeUrl()));
}

}  // namespace anttp
