// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/common/anttp_url.h"

#include "net/cookies/site_for_cookies.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/url_util.h"

namespace anttp {
namespace {

class AnttpUrlTest : public testing::Test {
 protected:
  url::ScopedSchemeRegistryForTests registry_;

  void SetUp() override {
    // As RegisterSchemes() does it.
    url::AddStandardScheme("anttp", url::SCHEME_WITH_HOST);
  }
};

constexpr char kLongHost[] =
    "subdomain."
    "15df7d1f7cd46d0b1b9f801e79958e1f77c006c84fbe403da710d28690120902";

TEST_F(AnttpUrlTest, ToTransportURL) {
  EXPECT_EQ(GURL("http://example/a?b#c"),
            ToTransportURL(GURL("anttp://example/a?b#c")));
  // The port and user info are already gone when the anttp:// URL is parsed.
  EXPECT_EQ(GURL("http://example/"),
            ToTransportURL(GURL("anttp://example:8080/")));
  EXPECT_EQ(GURL("http://example/a"),
            ToTransportURL(GURL("anttp://user:pass@example:8080/a")));
  EXPECT_EQ(GURL("https://example/"), ToTransportURL(GURL("https://example/")));
  EXPECT_EQ(GURL("data:,x"), ToTransportURL(GURL("data:,x")));
}

TEST_F(AnttpUrlTest, ToAnttpURL) {
  EXPECT_EQ(GURL("anttp://example/a"), ToAnttpURL(GURL("http://example/a")));
  EXPECT_EQ(GURL("anttp://example/a"), ToAnttpURL(GURL("https://example/a")));
  EXPECT_EQ(GURL("anttp://example/"),
            ToAnttpURL(GURL("https://example:8443/")));
  EXPECT_EQ(GURL("anttp://example/a"),
            ToAnttpURL(GURL("http://user:pass@example:8080/a")));
  EXPECT_EQ(GURL("about:blank"), ToAnttpURL(GURL("about:blank")));
}

TEST_F(AnttpUrlTest, ShouldRedirectToAnttp) {
  EXPECT_TRUE(ShouldRedirectToAnttp(GURL("http://example/a")));
  EXPECT_TRUE(ShouldRedirectToAnttp(GURL("https://example/a")));
  EXPECT_TRUE(ShouldRedirectToAnttp(
      GURL(std::string("http://") + kLongHost + "/index.html")));
  // https:// on loopback is still moved: AntTP doesn't serve TLS.
  EXPECT_TRUE(ShouldRedirectToAnttp(GURL("https://localhost/")));
  EXPECT_TRUE(ShouldRedirectToAnttp(GURL("https://127.0.0.1/")));

  // http:// on loopback stays on http://.
  EXPECT_FALSE(ShouldRedirectToAnttp(
      GURL("http://127.0.0.1/swagger-ui/index.html#/pnr_controller/x")));
  EXPECT_FALSE(ShouldRedirectToAnttp(GURL("http://localhost:18888/")));
  EXPECT_FALSE(ShouldRedirectToAnttp(GURL("http://127.0.0.2/")));
  EXPECT_FALSE(ShouldRedirectToAnttp(GURL("http://[::1]/")));
  EXPECT_FALSE(ShouldRedirectToAnttp(GURL("http://app.localhost/")));

  EXPECT_FALSE(ShouldRedirectToAnttp(GURL("anttp://example/")));
  EXPECT_FALSE(ShouldRedirectToAnttp(GURL("about:blank")));
}

TEST_F(AnttpUrlTest, PortsAndUserInfoAreDropped) {
  const GURL url("anttp://user:pass@example:8080/a?b#c");
  ASSERT_TRUE(url.is_valid());
  EXPECT_EQ("anttp://example/a?b#c", url.spec());
  EXPECT_FALSE(url.has_port());
  EXPECT_FALSE(url.has_username());
  EXPECT_FALSE(url.has_password());
  EXPECT_EQ(-1, url.EffectiveIntPort());

  const url::Origin origin = url::Origin::Create(url);
  EXPECT_EQ("anttp://example", origin.Serialize());
  EXPECT_EQ(0, origin.port());
  EXPECT_EQ(url::Origin::Create(GURL("anttp://example/")), origin);
}

TEST_F(AnttpUrlTest, ToAnttpRedirectURL) {
  EXPECT_EQ(GURL("anttp://example/a"),
            ToAnttpRedirectURL(GURL("https://example:444/a")));
  EXPECT_EQ(GURL("anttp://example/a"),
            ToAnttpRedirectURL(GURL("http://example:8080/a")));
  EXPECT_EQ(GURL("anttp://example/a"),
            ToAnttpRedirectURL(GURL("anttp://example/a")));
  // https:// on loopback is still moved, and loses its port.
  EXPECT_EQ(GURL("anttp://localhost/"),
            ToAnttpRedirectURL(GURL("https://localhost:18888/")));

  // AntTP's own pages keep their http:// URL, port included.
  EXPECT_EQ(GURL("http://localhost:18888/swagger-ui/"),
            ToAnttpRedirectURL(GURL("http://localhost:18888/swagger-ui/")));
  EXPECT_EQ(GURL("http://127.0.0.1:18888/"),
            ToAnttpRedirectURL(GURL("http://127.0.0.1:18888/")));
  EXPECT_EQ(GURL("http://[::1]:18888/"),
            ToAnttpRedirectURL(GURL("http://[::1]:18888/")));
}

TEST_F(AnttpUrlTest, LongLabelsSurviveRoundTrip) {
  const GURL anttp_url(std::string("anttp://") + kLongHost + "/index.html");
  ASSERT_TRUE(anttp_url.is_valid());
  EXPECT_EQ(kLongHost, anttp_url.host());
  EXPECT_EQ(anttp_url, ToAnttpURL(ToTransportURL(anttp_url)));
}

TEST_F(AnttpUrlTest, Origins) {
  EXPECT_EQ(url::Origin::Create(GURL("http://example")),
            ToTransportOrigin(url::Origin::Create(GURL("anttp://example"))));
  const url::Origin https = url::Origin::Create(GURL("https://example"));
  EXPECT_EQ(https, ToTransportOrigin(https));
  EXPECT_TRUE(ToTransportOrigin(url::Origin()).opaque());
  EXPECT_EQ(std::nullopt, ToTransportOrigin(std::optional<url::Origin>()));
}

TEST_F(AnttpUrlTest, SiteForCookies) {
  const auto anttp_site =
      net::SiteForCookies::FromUrl(GURL("anttp://example/x"));
  const auto http_site = net::SiteForCookies::FromUrl(GURL("http://example/"));
  EXPECT_TRUE(ToTransportSiteForCookies(anttp_site).IsEquivalent(http_site));
  EXPECT_TRUE(ToAnttpSiteForCookies(http_site).IsEquivalent(anttp_site));
  EXPECT_TRUE(ToTransportSiteForCookies(net::SiteForCookies()).IsNull());

  // Loopback http:// sites stay on http://, like their URLs.
  const auto loopback_site =
      net::SiteForCookies::FromUrl(GURL("http://localhost:18888/"));
  EXPECT_TRUE(ToAnttpSiteForCookies(loopback_site).IsEquivalent(loopback_site));
}

}  // namespace
}  // namespace anttp
