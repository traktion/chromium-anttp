// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ANTTP_COMMON_ANTTP_URL_H_
#define COMPONENTS_ANTTP_COMMON_ANTTP_URL_H_

#include <optional>

#include "url/gurl.h"
#include "url/origin.h"

namespace net {
class SiteForCookies;
}  // namespace net

// Mapping between the user-visible anttp:// scheme and the http:// transport
// used to talk to the AntTP proxy. anttp://h/p is carried as http://h/p, and
// both http:// and https:// URLs are shown as anttp://. anttp:// URLs never
// have a port or user info, so mapping to anttp:// drops them.
namespace anttp {

bool IsAnttpURL(const GURL& url);

// anttp://h/p -> http://h/p. Other URLs are returned unchanged.
GURL ToTransportURL(const GURL& url);

// http(s)://h:port/p -> anttp://h/p. Other URLs are returned unchanged.
GURL ToAnttpURL(const GURL& url);

// Whether a navigation to `url` should be moved to anttp://. True for http(s)
// URLs, except http:// on a loopback host (localhost, 127.0.0.0/8, [::1]).
// Those stay on http:// so AntTP's own pages, such as its Swagger UI, see an
// http: origin. They still go through the proxy.
bool ShouldRedirectToAnttp(const GURL& url);

// The URL a client should follow when AntTP redirects to `url`: anttp:// for
// http(s) URLs, except those ShouldRedirectToAnttp() exempts, which stay as
// they are, port included (for example http://localhost:18888/).
GURL ToAnttpRedirectURL(const GURL& url);

// Origin and site variants of ToTransportURL(). Opaque origins and
// non-anttp values are returned unchanged.
url::Origin ToTransportOrigin(const url::Origin& origin);
std::optional<url::Origin> ToTransportOrigin(
    const std::optional<url::Origin>& origin);
net::SiteForCookies ToTransportSiteForCookies(const net::SiteForCookies& site);

// Reverse of ToTransportSiteForCookies(), mapping http(s) to anttp. Loopback
// http:// sites, which ShouldRedirectToAnttp() exempts, are left as they are.
net::SiteForCookies ToAnttpSiteForCookies(const net::SiteForCookies& site);

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_COMMON_ANTTP_URL_H_
