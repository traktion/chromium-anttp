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

// Skips every default that anttp would otherwise add to the command line.
inline constexpr char kDisableAnttpDefaultsSwitch[] = "disable-anttp-defaults";

// Keeps omnibox search on. By default anttp turns the default search provider
// off, so typed input opens as a host instead of a search.
inline constexpr char kEnableAnttpSearchSwitch[] = "enable-anttp-search";

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_COMMON_ANTTP_CONSTANTS_H_
