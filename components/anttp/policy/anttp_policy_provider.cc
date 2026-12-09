// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/policy/anttp_policy_provider.h"

#include <string>
#include <utility>

#include "base/command_line.h"
#include "base/values.h"
#include "components/anttp/common/anttp_constants.h"
#include "components/policy/core/common/policy_bundle.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_namespace.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"

namespace anttp {

AnttpPolicyProvider::AnttpPolicyProvider() {
  RefreshPolicies(policy::PolicyFetchReason::kBrowserStart);
}

AnttpPolicyProvider::~AnttpPolicyProvider() = default;

void AnttpPolicyProvider::RefreshPolicies(policy::PolicyFetchReason reason) {
  UpdatePolicy(CreatePolicyBundle());
}

// static
policy::PolicyBundle AnttpPolicyProvider::CreatePolicyBundle() {
  policy::PolicyBundle bundle;
  policy::PolicyMap& chrome_policies = bundle.Get(
      policy::PolicyNamespace(policy::POLICY_DOMAIN_CHROME, std::string()));
  chrome_policies.Set(
      policy::key::kDefaultSearchProviderEnabled,
      policy::POLICY_LEVEL_RECOMMENDED, policy::POLICY_SCOPE_MACHINE,
      policy::POLICY_SOURCE_ENTERPRISE_DEFAULT, base::Value(false), nullptr);
  return bundle;
}

std::unique_ptr<policy::ConfigurationPolicyProvider> CreatePolicyProvider(
    const base::CommandLine& command_line) {
  if (command_line.HasSwitch(kDisableAnttpDefaultsSwitch) ||
      command_line.HasSwitch(kEnableAnttpSearchSwitch)) {
    return nullptr;
  }
  return std::make_unique<AnttpPolicyProvider>();
}

}  // namespace anttp
