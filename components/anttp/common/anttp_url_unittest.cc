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
    url::AddStandardScheme("anttp",
                           url::SCHEME_WITH_HOST_PORT_AND_USER_INFORMATION);
  }
};

constexpr char kLongHost[] =
    "subdomain."
    "15df7d1f7cd46d0b1b9f801e79958e1f77c006c84fbe403da710d28690120902";

TEST_F(AnttpUrlTest, ToTransportURL) {
  EXPECT_EQ(GURL("http://example/a?b#c"),
            ToTransportURL(GURL("anttp://example/a?b#c")));
  EXPECT_EQ(GURL("http://example:8080/"),
            ToTransportURL(GURL("anttp://example:8080/")));
  EXPECT_EQ(GURL("https://example/"), ToTransportURL(GURL("https://example/")));
  EXPECT_EQ(GURL("data:,x"), ToTransportURL(GURL("data:,x")));
}

TEST_F(AnttpUrlTest, ToAnttpURL) {
  EXPECT_EQ(GURL("anttp://example/a"), ToAnttpURL(GURL("http://example/a")));
  EXPECT_EQ(GURL("anttp://example/a"), ToAnttpURL(GURL("https://example/a")));
  EXPECT_EQ(GURL("anttp://example:8443/"),
            ToAnttpURL(GURL("https://example:8443/")));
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
}

}  // namespace
}  // namespace anttp
