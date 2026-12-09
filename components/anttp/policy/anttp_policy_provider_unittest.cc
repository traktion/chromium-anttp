// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/policy/anttp_policy_provider.h"

#include <memory>
#include <string>

#include "base/command_line.h"
#include "base/test/task_environment.h"
#include "base/values.h"
#include "components/anttp/common/anttp_constants.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_bundle.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_namespace.h"
#include "components/policy/core/common/policy_service_impl.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/core/common/schema_registry.h"
#include "components/policy/policy_constants.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace anttp {
namespace {

policy::PolicyNamespace ChromeNamespace() {
  return policy::PolicyNamespace(policy::POLICY_DOMAIN_CHROME, std::string());
}

TEST(AnttpPolicyProviderTest, DisablesDefaultSearchAsRecommendedDefault) {
  policy::PolicyBundle bundle = AnttpPolicyProvider::CreatePolicyBundle();
  const policy::PolicyMap::Entry* entry =
      bundle.Get(ChromeNamespace())
          .Get(policy::key::kDefaultSearchProviderEnabled);
  ASSERT_TRUE(entry);
  EXPECT_EQ(policy::POLICY_LEVEL_RECOMMENDED, entry->level);
  EXPECT_EQ(policy::POLICY_SCOPE_MACHINE, entry->scope);
  EXPECT_EQ(policy::POLICY_SOURCE_ENTERPRISE_DEFAULT, entry->source);
  EXPECT_EQ(base::Value(false), *entry->value(base::Value::Type::BOOLEAN));
}

TEST(AnttpPolicyProviderTest, ProviderPublishesBundle) {
  AnttpPolicyProvider provider;
  EXPECT_TRUE(
      provider.policies().Equals(AnttpPolicyProvider::CreatePolicyBundle()));
  EXPECT_TRUE(provider.IsInitializationComplete(policy::POLICY_DOMAIN_CHROME));
  EXPECT_TRUE(provider.IsFirstPolicyLoadComplete(policy::POLICY_DOMAIN_CHROME));
}

TEST(AnttpPolicyProviderTest, CreatedByDefault) {
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  EXPECT_TRUE(CreatePolicyProvider(command_line));
}

TEST(AnttpPolicyProviderTest, NotCreatedWithDisableAnttpDefaults) {
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  command_line.AppendSwitch(kDisableAnttpDefaultsSwitch);
  EXPECT_FALSE(CreatePolicyProvider(command_line));
}

TEST(AnttpPolicyProviderTest, NotCreatedWithEnableAnttpSearch) {
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  command_line.AppendSwitch(kEnableAnttpSearchSwitch);
  EXPECT_FALSE(CreatePolicyProvider(command_line));
}

// Real policy, added ahead of the anttp provider as the embedder does, wins at
// either level.
class AnttpPolicyProviderPriorityTest
    : public testing::TestWithParam<policy::PolicyLevel> {
 protected:
  void SetUp() override {
    platform_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    platform_provider_.Init();
    anttp_provider_.Init(&registry_);
  }

  void TearDown() override {
    policy_service_.reset();
    anttp_provider_.Shutdown();
    platform_provider_.Shutdown();
  }

  const base::Value* EffectiveValue() {
    policy::PolicyServiceImpl::Providers providers;
    providers.push_back(&platform_provider_);
    providers.push_back(&anttp_provider_);
    policy_service_ =
        std::make_unique<policy::PolicyServiceImpl>(std::move(providers));
    const policy::PolicyMap::Entry* entry =
        policy_service_->GetPolicies(ChromeNamespace())
            .Get(policy::key::kDefaultSearchProviderEnabled);
    return entry ? entry->value(base::Value::Type::BOOLEAN) : nullptr;
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  policy::SchemaRegistry registry_;
  testing::NiceMock<policy::MockConfigurationPolicyProvider> platform_provider_;
  AnttpPolicyProvider anttp_provider_;
  std::unique_ptr<policy::PolicyServiceImpl> policy_service_;
};

TEST_P(AnttpPolicyProviderPriorityTest, AnttpValueWithoutOtherPolicy) {
  const base::Value* value = EffectiveValue();
  ASSERT_TRUE(value);
  EXPECT_EQ(base::Value(false), *value);
}

TEST_P(AnttpPolicyProviderPriorityTest, RealPolicyWins) {
  policy::PolicyMap platform_policies;
  platform_policies.Set(policy::key::kDefaultSearchProviderEnabled, GetParam(),
                        policy::POLICY_SCOPE_MACHINE,
                        policy::POLICY_SOURCE_PLATFORM, base::Value(true),
                        nullptr);
  platform_provider_.UpdateChromePolicy(platform_policies);

  const base::Value* value = EffectiveValue();
  ASSERT_TRUE(value);
  EXPECT_EQ(base::Value(true), *value);
}

INSTANTIATE_TEST_SUITE_P(All,
                         AnttpPolicyProviderPriorityTest,
                         testing::Values(policy::POLICY_LEVEL_MANDATORY,
                                         policy::POLICY_LEVEL_RECOMMENDED));

}  // namespace
}  // namespace anttp
