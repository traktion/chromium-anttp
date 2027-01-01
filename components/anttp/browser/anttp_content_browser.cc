// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/anttp_content_browser.h"

#include <map>
#include <variant>
#include <vector>

#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "components/anttp/browser/anttp_admin_service.h"
#include "components/anttp/browser/anttp_redirect_interceptor.h"
#include "components/anttp/browser/anttp_url_loader_factory.h"
#include "components/anttp/browser/anttp_write_prompter.h"
#include "components/anttp/browser/webui/anttp_contacts_ui.h"
#include "components/anttp/browser/webui/anttp_permissions_ui.h"
#include "components/anttp/common/anttp_constants.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/dedicated_worker_creator.h"
#include "content/public/browser/dedicated_worker_service.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/child_process_id.h"
#include "net/cookies/site_for_cookies.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "third_party/blink/public/common/tokens/tokens.h"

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

ApiRefusedCallback& GetApiRefusedCallback() {
  static base::NoDestructor<ApiRefusedCallback> callback;
  return *callback;
}

// Finds the frame that a dedicated worker of `app` belongs to. Chromium doesn't
// say which worker a factory is for, so this takes any in the same process
// whose page is active, and one that the user can see if possible. They are all
// the same app.
class WorkerFrameFinder : public content::DedicatedWorkerService::Observer {
 public:
  WorkerFrameFinder(content::ChildProcessId process_id, const url::Origin& app)
      : process_id_(process_id), app_(app) {}

  content::GlobalRenderFrameHostId Find(
      content::DedicatedWorkerService* service) {
    service->EnumerateDedicatedWorkers(this);
    content::GlobalRenderFrameHostId hidden;
    for (const blink::DedicatedWorkerToken& worker : matches_) {
      // A nested worker's creator is another worker, so go up to the frame.
      auto it = creators_.find(worker);
      while (it != creators_.end()) {
        if (const auto* frame_id =
                std::get_if<content::GlobalRenderFrameHostId>(&it->second)) {
          content::RenderFrameHost* frame =
              content::RenderFrameHost::FromID(*frame_id);
          if (frame && frame->IsActive()) {
            if (content::WebContents::FromRenderFrameHost(frame)
                    ->GetVisibility() == content::Visibility::VISIBLE) {
              return *frame_id;
            }
            hidden = *frame_id;
          }
          break;
        }
        it = creators_.find(std::get<blink::DedicatedWorkerToken>(it->second));
      }
    }
    return hidden;
  }

  // content::DedicatedWorkerService::Observer:
  void OnWorkerCreated(const blink::DedicatedWorkerToken& worker_token,
                       content::ChildProcessId worker_process_id,
                       const url::Origin& security_origin,
                       content::DedicatedWorkerCreator creator) override {
    creators_.emplace(worker_token, creator);
    if (worker_process_id == process_id_ && security_origin == app_) {
      matches_.push_back(worker_token);
    }
  }
  void OnBeforeWorkerDestroyed(
      const blink::DedicatedWorkerToken& worker_token,
      content::DedicatedWorkerCreator creator) override {}
  void OnFinalResponseURLDetermined(
      const blink::DedicatedWorkerToken& worker_token,
      const GURL& url) override {}

 private:
  const content::ChildProcessId process_id_;
  const url::Origin app_;
  std::map<blink::DedicatedWorkerToken, content::DedicatedWorkerCreator>
      creators_;
  std::vector<blink::DedicatedWorkerToken> matches_;
};

void OnApiRefused(int render_process_id,
                  content::GlobalRenderFrameHostId frame_id,
                  const url::Origin& app) {
  if (!frame_id) {
    if (content::RenderProcessHost* process =
            content::RenderProcessHost::FromID(render_process_id)) {
      frame_id =
          WorkerFrameFinder(process->GetID(), app)
              .Find(
                  process->GetStoragePartition()->GetDedicatedWorkerService());
    }
  }
  if (GetApiRefusedCallback()) {
    GetApiRefusedCallback().Run(app, frame_id);
    return;
  }
  if (content::RenderFrameHost* frame =
          content::RenderFrameHost::FromID(frame_id)) {
    AnttpAdminService::GetOrCreate(frame->GetBrowserContext())
        .prompter()
        .OnApiRefused(app, frame_id);
  }
}

}  // namespace

void RegisterWebSafeScheme() {
  content::ChildProcessSecurityPolicy::GetInstance()->RegisterWebSafeScheme(
      kAnttpScheme);
}

void RegisterPermissionsPage() {
  AnttpPermissionsUI::Register();
}

void RegisterContactsPage() {
  AnttpContactsUI::Register();
}

void StartContactsCache(content::BrowserContext* browser_context) {
  if (!browser_context) {
    return;
  }
  AnttpAdminService::GetOrCreate(browser_context).contacts().Start();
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
  AnttpWritePrompter::ObserveTab(web_contents);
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

  client.on_api_refused = base::BindRepeating(
      &OnApiRefused, render_process_id,
      frame ? frame->GetGlobalId() : content::GlobalRenderFrameHostId(),
      client.initiator);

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

void SetApiRefusedCallbackForTesting(ApiRefusedCallback callback) {
  GetApiRefusedCallback() = std::move(callback);
}

}  // namespace anttp
