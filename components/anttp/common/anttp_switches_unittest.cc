// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/common/anttp_switches.h"

#include "base/command_line.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace anttp {
namespace {

base::CommandLine Apply(std::vector<std::string> args) {
  args.insert(args.begin(), "chrome");
  base::CommandLine command_line(args);
  ApplyDefaultSwitches(&command_line);
  return command_line;
}

TEST(AnttpSwitchesTest, DefaultsWithNoFlags) {
  const base::CommandLine cl = Apply({});
  EXPECT_EQ("localhost:18888", cl.GetSwitchValueASCII("proxy-server"));
  EXPECT_EQ("<-loopback>", cl.GetSwitchValueASCII("proxy-bypass-list"));
  EXPECT_EQ("MAP * ~NOTFOUND , EXCLUDE localhost , EXCLUDE 127.0.0.1",
            cl.GetSwitchValueASCII("host-resolver-rules"));
  EXPECT_TRUE(cl.HasSwitch("disable-quic"));
  EXPECT_TRUE(cl.HasSwitch("disable-background-networking"));
  EXPECT_EQ("disable_non_proxied_udp",
            cl.GetSwitchValueASCII("force-webrtc-ip-handling-policy"));
  EXPECT_TRUE(cl.HasSwitch("disable-component-update"));
  EXPECT_EQ(
      "RejectNonCompliantHttpHosts,HttpsUpgrades,NetworkTimeServiceQuerying,"
      "AimEnabled",
      cl.GetSwitchValueASCII("disable-features"));
}

TEST(AnttpSwitchesTest, ExplicitProxyWins) {
  const base::CommandLine cl = Apply({"--proxy-server=other:1234"});
  EXPECT_EQ("other:1234", cl.GetSwitchValueASCII("proxy-server"));
  EXPECT_FALSE(cl.HasSwitch("proxy-bypass-list"));
  EXPECT_FALSE(cl.HasSwitch("host-resolver-rules"));
}

TEST(AnttpSwitchesTest, OtherProxyModesWin) {
  for (const char* flag : {"--no-proxy-server", "--proxy-pac-url=http://pac/",
                           "--proxy-auto-detect"}) {
    EXPECT_FALSE(Apply({flag}).HasSwitch("proxy-server")) << flag;
  }
}

TEST(AnttpSwitchesTest, KeepsUserBypassListAndResolverRules) {
  const base::CommandLine cl =
      Apply({"--proxy-bypass-list=foo", "--host-resolver-rules=MAP a b"});
  EXPECT_EQ("foo", cl.GetSwitchValueASCII("proxy-bypass-list"));
  EXPECT_EQ("MAP a b", cl.GetSwitchValueASCII("host-resolver-rules"));
}

TEST(AnttpSwitchesTest, MergesDisabledFeatures) {
  const base::CommandLine cl =
      Apply({"--disable-features=Foo,HttpsUpgrades<Trial",
             "--enable-features=*RejectNonCompliantHttpHosts"});
  EXPECT_EQ(
      "Foo,HttpsUpgrades<Trial,NetworkTimeServiceQuerying,"
      "AimEnabled",
      cl.GetSwitchValueASCII("disable-features"));
}

TEST(AnttpSwitchesTest, ChildProcessesUnchanged) {
  EXPECT_FALSE(Apply({"--type=renderer"}).HasSwitch("proxy-server"));
}

TEST(AnttpSwitchesTest, OptOut) {
  const base::CommandLine cl = Apply({"--disable-anttp-defaults"});
  EXPECT_FALSE(cl.HasSwitch("proxy-server"));
  EXPECT_FALSE(cl.HasSwitch("disable-features"));
}

TEST(AnttpSwitchesTest, IsDefaultSwitchValue) {
  EXPECT_TRUE(IsDefaultSwitchValue(Apply({}), "host-resolver-rules"));
  EXPECT_FALSE(IsDefaultSwitchValue(Apply({"--host-resolver-rules=MAP a b"}),
                                    "host-resolver-rules"));
  EXPECT_FALSE(IsDefaultSwitchValue(Apply({}), "no-sandbox"));
}

}  // namespace
}  // namespace anttp
