// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ANTTP_BROWSER_ANTTP_URL_LOADER_FACTORY_H_
#define COMPONENTS_ANTTP_BROWSER_ANTTP_URL_LOADER_FACTORY_H_

#include <optional>

#include "base/functional/callback.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/isolation_info.h"
#include "services/network/public/cpp/self_deleting_url_loader_factory.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "url/origin.h"

namespace network {
struct ResourceRequest;
}  // namespace network

namespace anttp {

// Serves anttp:// requests by sending them as http:// to a network service
// URLLoaderFactory (which uses the AntTP proxy) and reporting redirects back
// as anttp://. Origins, referrers, site-for-cookies and isolation info are
// mapped the same way, so CORS and cookies see a consistent http:// world.
class AnttpURLLoaderFactory : public network::SelfDeletingURLLoaderFactory {
 public:
  // Set for factories handed to a renderer. Requests through such a factory
  // must come from `initiator`, cannot carry their own trusted params, and get
  // the isolation info returned by `get_isolation_info` attached on the way to
  // the network service. It is looked up per request because a frame's
  // factories are created before its document commits; it returns nullopt
  // once the frame is gone.
  struct RendererClient {
    RendererClient();
    RendererClient(RendererClient&&);
    RendererClient& operator=(RendererClient&&);
    ~RendererClient();

    url::Origin initiator;
    base::RepeatingCallback<std::optional<net::IsolationInfo>()>
        get_isolation_info;
    // Run when AntTP's REST API refuses a request, which the page only sees as
    // a network error. May be null.
    base::RepeatingClosure on_api_refused;
  };

  // `network_factory` must be a trusted factory, normally
  // StoragePartition::GetURLLoaderFactoryForBrowserProcess().
  static mojo::PendingRemote<network::mojom::URLLoaderFactory> Create(
      mojo::PendingRemote<network::mojom::URLLoaderFactory> network_factory,
      std::optional<RendererClient> renderer_client = std::nullopt);

  AnttpURLLoaderFactory(
      mojo::PendingRemote<network::mojom::URLLoaderFactory> network_factory,
      std::optional<RendererClient> renderer_client,
      mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver,
      base::SelfDeletingPassKey key);

  // network::mojom::URLLoaderFactory:
  void CreateLoaderAndStart(
      mojo::PendingReceiver<network::mojom::URLLoader> loader,
      int32_t request_id,
      uint32_t options,
      const network::ResourceRequest& request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation)
      override;

 private:
  ~AnttpURLLoaderFactory() override;

  mojo::Remote<network::mojom::URLLoaderFactory> network_factory_;
  const std::optional<RendererClient> renderer_client_;
};

// Exposed for tests: the anttp -> http mapping applied to every request.
net::IsolationInfo ToTransportIsolationInfo(const net::IsolationInfo& info);
void ToTransportRequest(network::ResourceRequest& request);

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_BROWSER_ANTTP_URL_LOADER_FACTORY_H_
