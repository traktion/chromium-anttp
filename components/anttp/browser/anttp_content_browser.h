// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ANTTP_BROWSER_ANTTP_CONTENT_BROWSER_H_
#define COMPONENTS_ANTTP_BROWSER_ANTTP_CONTENT_BROWSER_H_

#include <memory>
#include <optional>

#include "base/functional/callback.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/global_routing_id.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "services/network/public/mojom/url_loader_factory.mojom-forward.h"
#include "url/origin.h"

namespace content {
class BrowserContext;
class URLLoaderRequestInterceptor;
}  // namespace content

// Entry points for a ContentBrowserClient. Each one is meant to be called from
// the matching ContentBrowserClient method, so wiring anttp into an embedder
// is a handful of one-line calls.
namespace anttp {

using FactoryMap = content::ContentBrowserClient::NonNetworkURLLoaderFactoryMap;

// Call once at browser startup: lets renderers request anttp:// URLs.
void RegisterWebSafeScheme();

// Call once at browser startup: adds chrome://permissions.
void RegisterPermissionsPage();

// Call once at browser startup: adds chrome://contacts.
void RegisterContactsPage();

// Call once when a profile finishes initializing: loads contacts from AntTP
// and watches for changes in the background.
void StartContactsCache(content::BrowserContext* browser_context);

// True for anttp, so the embedder doesn't hand it to the OS.
bool IsHandledProtocol(std::string_view scheme);

// From CreateNonNetworkNavigationURLLoaderFactory(). Returns an invalid
// remote for other schemes.
mojo::PendingRemote<network::mojom::URLLoaderFactory>
CreateNavigationURLLoaderFactory(const std::string& scheme,
                                 content::FrameTreeNodeId frame_tree_node_id);

// From RegisterNonNetworkSubresourceURLLoaderFactories().
void RegisterSubresourceURLLoaderFactories(
    int render_process_id,
    int render_frame_id,
    const std::optional<url::Origin>& request_initiator_origin,
    FactoryMap* factories);

// From RegisterNonNetworkWorkerMainResourceURLLoaderFactories() and
// RegisterNonNetworkServiceWorkerUpdateURLLoaderFactories().
void RegisterBrowserURLLoaderFactories(content::BrowserContext* browser_context,
                                       FactoryMap* factories);

// From WillCreateURLLoaderRequestInterceptors(): redirects http(s)
// navigations to anttp://.
std::unique_ptr<content::URLLoaderRequestInterceptor>
CreateRedirectInterceptor();

// Replaces the prompt that is shown when AntTP's REST API refuses a request
// from `app`, which is the origin
// the browser has checked, not one given by the page. `frame_id` is empty if
// the request has no frame, e.g. from a service worker.
using ApiRefusedCallback =
    base::RepeatingCallback<void(const url::Origin& app,
                                 content::GlobalRenderFrameHostId frame_id)>;
void SetApiRefusedCallbackForTesting(ApiRefusedCallback callback);

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_BROWSER_ANTTP_CONTENT_BROWSER_H_
