// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/anttp_admin.h"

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

}  // namespace anttp
