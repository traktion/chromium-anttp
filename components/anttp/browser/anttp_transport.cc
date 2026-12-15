// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/anttp_transport.h"

#include "components/anttp/common/anttp_url.h"
#include "components/prefs/pref_service.h"
#include "components/proxy_config/pref_proxy_config_tracker_impl.h"
#include "components/proxy_config/proxy_config_pref_names.h"
#include "components/proxy_config/proxy_prefs.h"
#include "net/base/host_port_pair.h"
#include "net/base/proxy_chain.h"
#include "net/base/proxy_server.h"
#include "net/base/url_util.h"
#include "net/proxy_resolution/proxy_config.h"
#include "net/proxy_resolution/proxy_config_with_annotation.h"
#include "net/proxy_resolution/proxy_info.h"
#include "net/proxy_resolution/proxy_list.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace anttp {

bool IsTransportTrusted(const GURL& url, const PrefService& prefs) {
  // anttp:// pages and AntTP's own pages on http://localhost both go through
  // the proxy. The rest of http:// is moved to anttp:// before it loads.
  const bool is_loopback_http =
      url.SchemeIs(url::kHttpScheme) && net::IsLocalhost(url);
  if (!IsAnttpURL(url) && !is_loopback_http) {
    return false;
  }

  // Override rules pick a proxy per destination; don't try to second-guess
  // them.
  const PrefService::Preference* override_rules =
      prefs.FindPreference(proxy_config::prefs::kProxyOverrideRules);
  if (!override_rules || !override_rules->GetValue()->is_list() ||
      !override_rules->GetValue()->GetList().empty()) {
    return false;
  }

  net::ProxyConfigWithAnnotation config_with_annotation;
  const ProxyPrefs::ConfigState state =
      PrefProxyConfigTrackerImpl::ReadPrefConfig(
          &prefs, &config_with_annotation, /*policy_service=*/nullptr);
  // Anything that doesn't outrank the system settings may be replaced by
  // them, and those aren't known here.
  if (!PrefProxyConfigTrackerImpl::PrefPrecedes(state)) {
    return false;
  }

  const net::ProxyConfig& config = config_with_annotation.value();
  if (config.auto_detect() || config.has_pac_url()) {
    return false;
  }

  net::ProxyInfo info;
  config.proxy_rules().Apply(ToTransportURL(url), &info);
  if (info.is_empty() || info.is_direct()) {
    return false;
  }
  for (const net::ProxyChain& chain : info.proxy_list().AllChains()) {
    if (!chain.IsValid() || chain.is_direct()) {
      return false;
    }
    for (const net::ProxyServer& server : chain.proxy_servers()) {
      if (!net::HostStringIsLocalhost(server.host_port_pair().host())) {
        return false;
      }
    }
  }
  return true;
}

}  // namespace anttp
