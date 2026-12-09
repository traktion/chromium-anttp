// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ANTTP_COMMON_ANTTP_SCHEMES_H_
#define COMPONENTS_ANTTP_COMMON_ANTTP_SCHEMES_H_

#include "content/public/common/content_client.h"

namespace anttp {

// Registers anttp:// as an http-like scheme: standard (host, port, path),
// secure, CORS- and fetch-enabled, and allowed to use web storage and service
// workers. Call from ContentClient::AddAdditionalSchemes().
void RegisterSchemes(content::ContentClient::Schemes* schemes);

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_COMMON_ANTTP_SCHEMES_H_
