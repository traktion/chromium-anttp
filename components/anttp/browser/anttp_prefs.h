// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ANTTP_BROWSER_ANTTP_PREFS_H_
#define COMPONENTS_ANTTP_BROWSER_ANTTP_PREFS_H_

class PrefRegistrySimple;

namespace anttp {

// Changes the defaults of already-registered profile prefs. Only defaults
// change, so a user's own setting still wins:
//  - Preloading (preconnect, prefetch, DNS prefetch) is off. Predictions
//    would only send AntTP connections it can't use, such as https
//    preconnects for URLs that are about to be redirected to anttp://.
// Call at the end of the embedder's profile pref registration.
void OverrideProfilePrefDefaults(PrefRegistrySimple* registry);

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_BROWSER_ANTTP_PREFS_H_
