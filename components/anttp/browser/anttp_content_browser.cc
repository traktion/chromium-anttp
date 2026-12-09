// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/anttp_content_browser.h"

#include "base/functional/bind.h"
#include "components/anttp/browser/anttp_redirect_interceptor.h"
#include "components/anttp/browser/anttp_url_loader_factory.h"
#include "components/anttp/common/anttp_constants.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "net/cookies/site_for_cookies.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"

namespace anttp {

namespace {

mojo::PendingRemote<network::mojom::URLLoaderFactory> NetworkFactory(
    content::StoragePartition* storage_partition) {
  mojo::PendingRemote<network::mojom::URLLoaderFactory> remote;
  storage_partition->GetURLLoaderFactoryForBrowserProcess()->Clone(
      remote.InitWithNewPipeAndPassReceiver());
  return remote;
}

std::optional<net::IsolationInfo> FrameIsolationInfo(
    content::GlobalRenderFrameHostId frame_id) {
  content::RenderFrameHost* frame = content::RenderFrameHost::FromID(frame_id);
  if (!frame) {
    return std::nullopt;
  }
  return frame->GetIsolationInfoForSubresources();
}

}  // namespace

void RegisterWebSafeScheme() {
  content::ChildProcessSecurityPolicy::GetInstance()->RegisterWebSafeScheme(
      kAnttpScheme);
}

bool IsHandledProtocol(std::string_view scheme) {
  return scheme == kAnttpScheme;
}

mojo::PendingRemote<network::mojom::URLLoaderFactory>
CreateNavigationURLLoaderFactory(const std::string& scheme,
                                 content::FrameTreeNodeId frame_tree_node_id) {
  if (scheme != kAnttpScheme) {
    return {};
  }
  content::WebContents* web_contents =
      content::WebContents::FromFrameTreeNodeId(frame_tree_node_id);
  if (!web_contents) {
    return {};
  }
  // Navigation requests carry trusted params (isolation info) and need the
  // trusted browser-process factory.
  return AnttpURLLoaderFactory::Create(NetworkFactory(
      web_contents->GetBrowserContext()->GetDefaultStoragePartition()));
}

void RegisterSubresourceURLLoaderFactories(
    int render_process_id,
    int render_frame_id,
    const std::optional<url::Origin>& request_initiator_origin,
    FactoryMap* factories) {
  content::RenderProcessHost* process =
      content::RenderProcessHost::FromID(render_process_id);
  if (!process) {
    return;
  }
  content::RenderFrameHost* frame =
      content::RenderFrameHost::FromID(render_process_id, render_frame_id);

  AnttpURLLoaderFactory::RendererClient client;
  if (request_initiator_origin) {
    client.initiator = *request_initiator_origin;
  } else if (frame) {
    client.initiator = frame->GetLastCommittedOrigin();
  }
  if (frame) {
    client.get_isolation_info =
        base::BindRepeating(&FrameIsolationInfo, frame->GetGlobalId());
  } else {
    // Workers: no frame, so isolate by the initiator alone.
    client.get_isolation_info = base::BindRepeating(
        [](const net::IsolationInfo& info) {
          return std::optional<net::IsolationInfo>(info);
        },
        net::IsolationInfo::Create(
            net::IsolationInfo::RequestType::kOther, client.initiator,
            client.initiator,
            net::SiteForCookies::FromOrigin(client.initiator)));
  }

  factories->emplace(
      kAnttpScheme,
      AnttpURLLoaderFactory::Create(
          NetworkFactory(process->GetStoragePartition()), std::move(client)));
}

void RegisterBrowserURLLoaderFactories(content::BrowserContext* browser_context,
                                       FactoryMap* factories) {
  factories->emplace(kAnttpScheme,
                     AnttpURLLoaderFactory::Create(NetworkFactory(
                         browser_context->GetDefaultStoragePartition())));
}

std::unique_ptr<content::URLLoaderRequestInterceptor>
CreateRedirectInterceptor() {
  return std::make_unique<AnttpRedirectInterceptor>();
}

}  // namespace anttp
