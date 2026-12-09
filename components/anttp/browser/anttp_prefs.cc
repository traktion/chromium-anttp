// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/anttp_prefs.h"

#include "base/values.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_store.h"

namespace anttp {

namespace {

// From chrome/common/pref_names.h and chrome/browser/preloading/
// preloading_prefs.h, spelled out to keep this component independent of
// //chrome.
constexpr char kNetworkPredictionOptions[] = "net.network_prediction_options";
constexpr int kNetworkPredictionDisabled = 2;

void OverrideDefault(PrefRegistrySimple* registry,
                     const char* name,
                     base::Value value) {
  if (registry->defaults()->GetValue(name, nullptr)) {
    registry->SetDefaultPrefValue(name, std::move(value));
  }
}

}  // namespace

void OverrideProfilePrefDefaults(PrefRegistrySimple* registry) {
  OverrideDefault(registry, kNetworkPredictionOptions,
                  base::Value(kNetworkPredictionDisabled));
}

}  // namespace anttp
