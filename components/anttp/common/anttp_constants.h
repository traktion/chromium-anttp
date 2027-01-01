// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ANTTP_COMMON_ANTTP_CONSTANTS_H_
#define COMPONENTS_ANTTP_COMMON_ANTTP_CONSTANTS_H_

namespace anttp {

// The URL scheme served by AntTP, e.g. anttp://<address>/index.html.
inline constexpr char kAnttpScheme[] = "anttp";

// The AntTP endpoint used when no proxy is given on the command line. This is
// the single place the endpoint is defined; an embedded AntTP will replace it.
inline constexpr char kDefaultProxyServer[] = "localhost:18888";

// The reserved host of AntTP's REST API, which apps write through.
inline constexpr char kRestApiHost[] = "v1.rest.api";

// Skips every default that anttp would otherwise add to the command line.
inline constexpr char kDisableAnttpDefaultsSwitch[] = "disable-anttp-defaults";

// Keeps omnibox search on. By default anttp turns the default search provider
// off, so typed input opens as a host instead of a search.
inline constexpr char kEnableAnttpSearchSwitch[] = "enable-anttp-search";

// chrome://permissions, where the user manages which apps may write.
inline constexpr char kPermissionsPageHost[] = "permissions";

// chrome://contacts, where the user manages known and blocked identities.
inline constexpr char kContactsPageHost[] = "contacts";

// AntTP's private admin API: its port on 127.0.0.1, and the file AntTP writes
// its token to. They are only needed if AntTP was told to use other ones.
inline constexpr int kDefaultAdminPort = 18886;
inline constexpr char kAnttpAdminPortSwitch[] = "anttp-admin-port";
inline constexpr char kAnttpAdminTokenFileSwitch[] = "anttp-admin-token-file";

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_COMMON_ANTTP_CONSTANTS_H_
