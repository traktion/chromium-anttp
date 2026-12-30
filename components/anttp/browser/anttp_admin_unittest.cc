// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/anttp_admin.h"

#include "testing/gtest/include/gtest/gtest.h"
#include "url/url_util.h"

namespace anttp {
namespace {

TEST(AnttpAdminTest, IsSharedOrigin) {
  // As RegisterSchemes() does it.
  url::ScopedSchemeRegistryForTests scoped_registry;
  url::AddStandardScheme("anttp", url::SCHEME_WITH_HOST);

  for (const char* shared :
       {"http://localhost:18888", "anttp://localhost:18888",
        "anttp://localhost", "anttp://127.0.0.1:18888", "anttp://192.168.1.2",
        "http://[::1]:18888", "anttp://[::1]"}) {
    EXPECT_TRUE(IsSharedOrigin(shared)) << shared;
  }
  for (const char* own : {"anttp://my-app", "anttp://localhost.my-app",
                          "anttp://my-app.localhost", "none", ""}) {
    EXPECT_FALSE(IsSharedOrigin(own)) << own;
  }
}

}  // namespace
}  // namespace anttp
