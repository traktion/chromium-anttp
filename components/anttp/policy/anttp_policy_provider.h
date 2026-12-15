// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ANTTP_POLICY_ANTTP_POLICY_PROVIDER_H_
#define COMPONENTS_ANTTP_POLICY_ANTTP_POLICY_PROVIDER_H_

#include <memory>

#include "components/policy/core/common/configuration_policy_provider.h"

namespace base {
class CommandLine;
}  // namespace base

namespace policy {
class PolicyBundle;
}  // namespace policy

namespace anttp {

// Supplies anttp's policy defaults, with the lowest priority of any provider:
//  - DefaultSearchProviderEnabled = false, so omnibox input opens as a host
//    (and is then redirected to anttp://) instead of starting a search.
//
// The policies are set at the recommended level with the enterprise-default
// source, so:
//  - any real policy (mandatory or recommended) wins, and
//  - a user can still choose a search engine in Settings, because a user-set
//    pref outranks a recommended one.
//
// This provider is not counted as machine-level policy, so it doesn't make the
// browser show as managed.
class AnttpPolicyProvider : public policy::ConfigurationPolicyProvider {
 public:
  AnttpPolicyProvider();
  AnttpPolicyProvider(const AnttpPolicyProvider&) = delete;
  AnttpPolicyProvider& operator=(const AnttpPolicyProvider&) = delete;
  ~AnttpPolicyProvider() override;

  // policy::ConfigurationPolicyProvider:
  void RefreshPolicies(policy::PolicyFetchReason reason) override;

  // Returns the policies this provider supplies.
  static policy::PolicyBundle CreatePolicyBundle();
};

// Returns the anttp policy provider, or nullptr when `command_line` has
// --disable-anttp-defaults or --enable-anttp-search. The embedder adds it
// after every other provider, for both browser and profile policy.
std::unique_ptr<policy::ConfigurationPolicyProvider> CreatePolicyProvider(
    const base::CommandLine& command_line);

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_POLICY_ANTTP_POLICY_PROVIDER_H_
