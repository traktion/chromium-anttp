// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ANTTP_BROWSER_ANTTP_TRANSPORT_H_
#define COMPONENTS_ANTTP_BROWSER_ANTTP_TRANSPORT_H_

class GURL;
class PrefService;

namespace anttp {

// Returns true if requests for `url` reach AntTP over a transport the browser
// can vouch for, so the page can be shown as secure even though it has no TLS
// certificate. This is the one place that decides it.
//
// Today AntTP runs as a separate proxy, so this means: `url` is an anttp://
// URL, or an http:// URL on a loopback host (AntTP's own pages, such as its
// Swagger UI, which aren't moved to anttp://), and the effective proxy for it,
// read from the `proxy` pref in `prefs` (the profile's prefs, so command line,
// policy and extension settings are all covered), is a fixed proxy on a
// loopback address. PAC scripts,
// auto-detect, system settings, direct connections, a DIRECT fallback and
// per-destination proxy override rules are never trusted.
//
// When AntTP is built into the browser, this should instead trust responses
// served by the built-in handler.
bool IsTransportTrusted(const GURL& url, const PrefService& prefs);

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_BROWSER_ANTTP_TRANSPORT_H_
