// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/anttp_redirect_interceptor.h"

#include <string>

#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/stringprintf.h"
#include "base/time/time.h"
#include "components/anttp/common/anttp_url.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "net/http/http_util.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/url_response_head.mojom.h"

namespace anttp {

AnttpRedirectInterceptor::AnttpRedirectInterceptor() = default;
AnttpRedirectInterceptor::~AnttpRedirectInterceptor() = default;

void AnttpRedirectInterceptor::MaybeCreateLoader(
    const network::ResourceRequest& request,
    content::BrowserContext* browser_context,
    LoaderCallback callback) {
  if (!ShouldRedirectToAnttp(request.url)) {
    std::move(callback).Run({});
    return;
  }
  std::move(callback).Run(base::BindOnce(&AnttpRedirectInterceptor::Redirect,
                                         weak_factory_.GetWeakPtr(),
                                         ToAnttpURL(request.url)));
}

void AnttpRedirectInterceptor::Redirect(
    const GURL& new_url,
    const network::ResourceRequest& request,
    mojo::PendingReceiver<network::mojom::URLLoader> receiver,
    mojo::PendingRemote<network::mojom::URLLoaderClient> client) {
  receiver_.reset();
  client_.reset();
  receiver_.Bind(std::move(receiver));
  receiver_.set_disconnect_handler(
      base::BindOnce(&AnttpRedirectInterceptor::OnConnectionClosed,
                     weak_factory_.GetWeakPtr()));
  client_.Bind(std::move(client));

  auto head = network::mojom::URLResponseHead::New();
  head->request_start = base::TimeTicks::Now();
  head->response_start = head->request_start;
  head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(base::StringPrintf(
          "HTTP/1.1 %d Temporary Redirect\n"
          "Location: %s\n"
          "Non-Authoritative-Reason: AnTTP\n",
          net::HTTP_TEMPORARY_REDIRECT, new_url.spec().c_str())));

  // A 307 keeps the method and body, so form posts survive the redirect.
  const net::RedirectInfo redirect_info =
      net::RedirectInfo::ComputeRedirectInfo(
          request.method, request.url, request.site_for_cookies,
          request.update_first_party_url_on_redirect
              ? net::RedirectInfo::FirstPartyURLPolicy::UPDATE_URL_ON_REDIRECT
              : net::RedirectInfo::FirstPartyURLPolicy::NEVER_CHANGE_URL,
          request.referrer_policy, request.referrer.spec(),
          request.request_initiator, net::HTTP_TEMPORARY_REDIRECT, new_url,
          /*referrer_policy_header=*/std::nullopt,
          /*insecure_scheme_was_upgraded=*/false);
  client_->OnReceiveRedirect(redirect_info, std::move(head));
}

void AnttpRedirectInterceptor::OnConnectionClosed() {
  receiver_.reset();
  client_.reset();
}

}  // namespace anttp
