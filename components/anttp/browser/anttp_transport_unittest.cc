// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/anttp_transport.h"

#include <string>
#include <vector>

#include "base/values.h"
#include "components/prefs/testing_pref_service.h"
#include "components/proxy_config/pref_proxy_config_tracker_impl.h"
#include "components/proxy_config/proxy_config_dictionary.h"
#include "components/proxy_config/proxy_config_pref_names.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/url_util.h"

namespace anttp {
namespace {

constexpr char kAnttpUrl[] = "anttp://example/index.html";

class AnttpTransportTest : public testing::Test {
 protected:
  void SetUp() override {
    url::AddStandardScheme("anttp",
                           url::SCHEME_WITH_HOST_PORT_AND_USER_INFORMATION);
    PrefProxyConfigTrackerImpl::RegisterProfilePrefs(prefs_.registry());
  }

  // Sets a fixed proxy the way --proxy-server does: a value that outranks
  // the system settings.
  void SetFixedProxy(const std::string& server,
                     const std::string& bypass = "<-loopback>") {
    prefs_.SetUserPref(
        proxy_config::prefs::kProxy,
        base::Value(ProxyConfigDictionary::CreateFixedServers(server, bypass)));
  }

  bool IsTrusted(const char* url = kAnttpUrl) {
    return IsTransportTrusted(GURL(url), prefs_);
  }

  url::ScopedSchemeRegistryForTests registry_;
  TestingPrefServiceSimple prefs_;
};

TEST_F(AnttpTransportTest, LoopbackProxyIsTrusted) {
  for (const char* server :
       {"localhost:18888", "127.0.0.1:18888", "127.1.2.3:18888", "[::1]:18888",
        "http://localhost:18888"}) {
    SCOPED_TRACE(server);
    SetFixedProxy(server);
    EXPECT_TRUE(IsTrusted());
  }
}

TEST_F(AnttpTransportTest, OnlyAnttpUrls) {
  SetFixedProxy("localhost:18888");
  EXPECT_FALSE(IsTrusted("http://example/"));
  EXPECT_FALSE(IsTrusted("https://example/"));
  EXPECT_FALSE(IsTrusted("https://localhost/"));
  EXPECT_FALSE(IsTrusted("about:blank"));
}

// AntTP's own pages stay on http:// on loopback hosts and still go through
// the proxy.
TEST_F(AnttpTransportTest, LoopbackHttpIsTrusted) {
  SetFixedProxy("localhost:18888");
  for (const char* url : {"http://localhost/swagger-ui/index.html",
                          "http://127.0.0.1:18888/", "http://[::1]/"}) {
    SCOPED_TRACE(url);
    EXPECT_TRUE(IsTrusted(url));
  }
}

TEST_F(AnttpTransportTest, LoopbackHttpNeedsLoopbackProxy) {
  SetFixedProxy("10.0.0.1:18888");
  EXPECT_FALSE(IsTrusted("http://localhost/"));
}

TEST_F(AnttpTransportTest, LoopbackHttpBypassingTheProxyIsNotTrusted) {
  // Without "<-loopback>", loopback hosts skip the proxy by default.
  SetFixedProxy("localhost:18888", "");
  EXPECT_FALSE(IsTrusted("http://localhost/"));
  EXPECT_TRUE(IsTrusted());
}

TEST_F(AnttpTransportTest, RemoteProxyIsNotTrusted) {
  for (const char* server :
       {"10.0.0.1:18888", "proxy.example:18888", "[2001:db8::1]:18888",
        "https://localhost.example:443"}) {
    SCOPED_TRACE(server);
    SetFixedProxy(server);
    EXPECT_FALSE(IsTrusted());
  }
}

TEST_F(AnttpTransportTest, AnyRemoteProxyInTheListIsNotTrusted) {
  SetFixedProxy("localhost:18888,10.0.0.1:18888");
  EXPECT_FALSE(IsTrusted());
}

TEST_F(AnttpTransportTest, DirectFallbackIsNotTrusted) {
  SetFixedProxy("localhost:18888,direct://");
  EXPECT_FALSE(IsTrusted());
}

TEST_F(AnttpTransportTest, PerSchemeRules) {
  // anttp:// is carried as http://, so the http rule is the one that counts.
  SetFixedProxy("http=localhost:18888;https=10.0.0.1:443");
  EXPECT_TRUE(IsTrusted());
  SetFixedProxy("http=10.0.0.1:18888;https=localhost:443");
  EXPECT_FALSE(IsTrusted());
}

TEST_F(AnttpTransportTest, BypassedHostIsNotTrusted) {
  SetFixedProxy("localhost:18888", "example");
  EXPECT_FALSE(IsTrusted());
  EXPECT_TRUE(IsTrusted("anttp://other/"));
}

TEST_F(AnttpTransportTest, OtherModesAreNotTrusted) {
  std::vector<base::DictValue> dicts;
  dicts.push_back(ProxyConfigDictionary::CreateSystem());
  dicts.push_back(ProxyConfigDictionary::CreateDirect());
  dicts.push_back(ProxyConfigDictionary::CreateAutoDetect());
  dicts.push_back(ProxyConfigDictionary::CreatePacScript(
      "http://localhost/proxy.pac", /*pac_mandatory=*/false));
  for (const base::DictValue& dict : dicts) {
    SCOPED_TRACE(dict.DebugString());
    prefs_.SetUserPref(proxy_config::prefs::kProxy, base::Value(dict.Clone()));
    EXPECT_FALSE(IsTrusted());
  }
}

TEST_F(AnttpTransportTest, DefaultIsNotTrusted) {
  // The registered default is the system settings.
  EXPECT_FALSE(IsTrusted());
}

TEST_F(AnttpTransportTest, PolicyProxyIsChecked) {
  SetFixedProxy("localhost:18888");
  prefs_.SetManagedPref(proxy_config::prefs::kProxy,
                        base::Value(ProxyConfigDictionary::CreateFixedServers(
                            "10.0.0.1:18888", "")));
  EXPECT_FALSE(IsTrusted());

  prefs_.SetManagedPref(proxy_config::prefs::kProxy,
                        base::Value(ProxyConfigDictionary::CreateFixedServers(
                            "127.0.0.1:18888", "")));
  EXPECT_TRUE(IsTrusted());
}

TEST_F(AnttpTransportTest, RecommendedProxyIsNotTrusted) {
  // A recommended value gives way to the system settings when they exist.
  prefs_.SetRecommendedPref(
      proxy_config::prefs::kProxy,
      base::Value(
          ProxyConfigDictionary::CreateFixedServers("localhost:18888", "")));
  EXPECT_FALSE(IsTrusted());
}

TEST_F(AnttpTransportTest, OverrideRulesAreNotTrusted) {
  SetFixedProxy("localhost:18888");
  base::ListValue rules;
  rules.Append(base::DictValue());
  prefs_.SetManagedPref(proxy_config::prefs::kProxyOverrideRules,
                        std::move(rules));
  EXPECT_FALSE(IsTrusted());
}

}  // namespace
}  // namespace anttp
