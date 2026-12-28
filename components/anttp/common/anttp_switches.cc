// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/common/anttp_switches.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "base/base_switches.h"
#include "base/command_line.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "components/anttp/common/anttp_constants.h"
#include "content/public/common/content_switches.h"
#include "services/network/public/cpp/network_switches.h"

namespace anttp {

namespace {

// Chrome-layer switch names, spelled out to keep this component independent
// of //chrome.
constexpr char kProxyServer[] = "proxy-server";
constexpr char kProxyBypassList[] = "proxy-bypass-list";
constexpr char kNoProxyServer[] = "no-proxy-server";
constexpr char kProxyPacUrl[] = "proxy-pac-url";
constexpr char kProxyAutoDetect[] = "proxy-auto-detect";
constexpr char kDisableQuic[] = "disable-quic";
constexpr char kDisableBackgroundNetworking[] = "disable-background-networking";
constexpr char kDisableComponentUpdate[] = "disable-component-update";

// Removes Chromium's implicit proxy bypass for localhost and loopback.
constexpr char kDefaultBypassList[] = "<-loopback>";

// Every hostname lookup fails, except for AntTP itself: the proxy, and the
// admin API on 127.0.0.1. Requests sent to the proxy never resolve hostnames
// locally, so this only stops leaks.
constexpr char kDefaultHostResolverRules[] =
    "MAP * ~NOTFOUND , EXCLUDE localhost , EXCLUDE 127.0.0.1";

constexpr char kWebRtcProxiedUdpOnly[] = "disable_non_proxied_udp";

constexpr const char* kFeaturesToDisable[] = {
    // Lets hosts with labels over 63 characters (Autonomi addresses) load.
    "RejectNonCompliantHttpHosts",
    // AntTP serves plain http through the proxy; never try https first.
    "HttpsUpgrades",
    // Google services AntTP can't serve; they would only send it requests.
    "NetworkTimeServiceQuerying",
    "AimEnabled",
};

// Returns the feature names in a --enable/--disable-features value, without
// the "*" prefix, "<trial" suffix or ":params".
std::vector<std::string> FeatureNames(std::string_view list) {
  std::vector<std::string> names;
  for (std::string_view entry : base::SplitStringPiece(
           list, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    if (entry.starts_with("*")) {
      entry.remove_prefix(1);
    }
    entry = entry.substr(0, entry.find_first_of("<:"));
    names.emplace_back(entry);
  }
  return names;
}

void AppendSwitchIfMissing(base::CommandLine* command_line,
                           std::string_view name,
                           std::string_view value = {}) {
  if (!command_line->HasSwitch(name)) {
    command_line->AppendSwitchASCII(name, value);
  }
}

void MergeDisabledFeatures(base::CommandLine* command_line) {
  const std::vector<std::string> enabled = FeatureNames(
      command_line->GetSwitchValueASCII(switches::kEnableFeatures));
  std::string disabled_value =
      command_line->GetSwitchValueASCII(switches::kDisableFeatures);
  const std::vector<std::string> disabled = FeatureNames(disabled_value);

  bool changed = false;
  for (const char* feature : kFeaturesToDisable) {
    if (std::ranges::contains(enabled, feature) ||
        std::ranges::contains(disabled, feature)) {
      continue;
    }
    if (!disabled_value.empty()) {
      disabled_value += ",";
    }
    disabled_value += feature;
    changed = true;
  }
  if (changed) {
    command_line->RemoveSwitch(switches::kDisableFeatures);
    command_line->AppendSwitchASCII(switches::kDisableFeatures, disabled_value);
  }
}

}  // namespace

void ApplyDefaultSwitches(base::CommandLine* command_line) {
  if (command_line->HasSwitch(switches::kProcessType) ||
      command_line->HasSwitch(kDisableAnttpDefaultsSwitch)) {
    return;
  }

  const bool proxy_specified = command_line->HasSwitch(kProxyServer) ||
                               command_line->HasSwitch(kNoProxyServer) ||
                               command_line->HasSwitch(kProxyPacUrl) ||
                               command_line->HasSwitch(kProxyAutoDetect);
  if (!proxy_specified) {
    command_line->AppendSwitchASCII(kProxyServer, kDefaultProxyServer);
    AppendSwitchIfMissing(command_line, kProxyBypassList, kDefaultBypassList);
    AppendSwitchIfMissing(command_line, network::switches::kHostResolverRules,
                          kDefaultHostResolverRules);
  }

  AppendSwitchIfMissing(command_line, kDisableQuic);
  AppendSwitchIfMissing(command_line, kDisableBackgroundNetworking);
  AppendSwitchIfMissing(command_line, kDisableComponentUpdate);
  AppendSwitchIfMissing(command_line, switches::kForceWebRtcIPHandlingPolicy,
                        kWebRtcProxiedUdpOnly);
  MergeDisabledFeatures(command_line);
}

bool IsDefaultSwitchValue(const base::CommandLine& command_line,
                          std::string_view name) {
  return name == network::switches::kHostResolverRules &&
         command_line.GetSwitchValueASCII(name) == kDefaultHostResolverRules;
}

}  // namespace anttp
