// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/renderer/anttp_renderer.h"

#include "components/anttp/common/anttp_constants.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/public/web/web_security_policy.h"

namespace anttp {

void RegisterRendererSchemes() {
  const blink::WebString scheme = blink::WebString::FromAscii(kAnttpScheme);
  blink::WebSecurityPolicy::RegisterURLSchemeAsSupportingFetchAPI(scheme);
  blink::WebSecurityPolicy::RegisterURLSchemeAsAllowingServiceWorkers(scheme);
  blink::WebSecurityPolicy::RegisterURLSchemeAsAllowedForReferrer(scheme);
}

}  // namespace anttp
