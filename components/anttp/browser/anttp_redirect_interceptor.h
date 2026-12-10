// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ANTTP_BROWSER_ANTTP_REDIRECT_INTERCEPTOR_H_
#define COMPONENTS_ANTTP_BROWSER_ANTTP_REDIRECT_INTERCEPTOR_H_

#include "base/memory/weak_ptr.h"
#include "content/public/browser/url_loader_request_interceptor.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/network/public/mojom/url_loader.mojom.h"

namespace anttp {

// Answers every http:// and https:// navigation with an internal 307 redirect
// to the same URL on anttp://, so links, typed URLs and bookmarks all end up
// on anttp://. The same approach as HttpsUpgradesInterceptor. http:// on
// loopback hosts is left alone; see ShouldRedirectToAnttp().
class AnttpRedirectInterceptor : public content::URLLoaderRequestInterceptor,
                                 public network::mojom::URLLoader {
 public:
  AnttpRedirectInterceptor();
  AnttpRedirectInterceptor(const AnttpRedirectInterceptor&) = delete;
  AnttpRedirectInterceptor& operator=(const AnttpRedirectInterceptor&) = delete;
  ~AnttpRedirectInterceptor() override;

  // content::URLLoaderRequestInterceptor:
  void MaybeCreateLoader(const network::ResourceRequest& request,
                         content::BrowserContext* browser_context,
                         LoaderCallback callback) override;

  // network::mojom::URLLoader. The navigation restarts with a new loader for
  // the anttp:// URL, so these are never needed.
  void FollowRedirect(
      network::HttpRequestHeadersUpdateParams headers_update_params,
      const std::optional<GURL>& new_url) override {}
  void SetPriority(net::RequestPriority priority,
                   int32_t intra_priority_value) override {}

 private:
  void Redirect(const GURL& new_url,
                const network::ResourceRequest& request,
                mojo::PendingReceiver<network::mojom::URLLoader> receiver,
                mojo::PendingRemote<network::mojom::URLLoaderClient> client);
  void OnConnectionClosed();

  mojo::Receiver<network::mojom::URLLoader> receiver_{this};
  mojo::Remote<network::mojom::URLLoaderClient> client_;
  base::WeakPtrFactory<AnttpRedirectInterceptor> weak_factory_{this};
};

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_BROWSER_ANTTP_REDIRECT_INTERCEPTOR_H_
