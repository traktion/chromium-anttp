// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/anttp_url_loader_factory.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/memory/self_deleting.h"
#include "components/anttp/common/anttp_constants.h"
#include "components/anttp/common/anttp_url.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "net/base/net_errors.h"
#include "net/http/http_request_headers.h"
#include "net/url_request/redirect_info.h"
#include "net/url_request/redirect_util.h"
#include "services/network/public/cpp/http_request_headers_update_params.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/mojom/cors.mojom.h"
#include "services/network/public/mojom/early_hints.mojom.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"

namespace anttp {

namespace {

// Matches net::URLRequest's own limit.
constexpr int kMaxRedirects = 20;

// AntTP refuses an app's preflight or request by leaving out the CORS headers.
// Other CORS errors are mistakes by the app, which permission wouldn't fix.
bool IsRefusal(const network::URLLoaderCompletionStatus& status) {
  if (!status.cors_error_status) {
    return false;
  }
  const network::mojom::CorsError error = status.cors_error_status->cors_error;
  return error == network::mojom::CorsError::kMissingAllowOriginHeader ||
         error == network::mojom::CorsError::kPreflightMissingAllowOriginHeader;
}

// Carries one anttp:// request. Redirects reported by the network service are
// shown to the client as anttp:// (dropping any port), except loopback http://
// targets such as AntTP's own pages, which keep their URL. When the client
// follows one, a new http:// request is started. That way an https:// redirect
// target is also fetched as http:// through AntTP, matching the anttp:// URL
// the client sees.
class AnttpURLLoader : public network::mojom::URLLoader,
                       public network::mojom::URLLoaderClient {
 public:
  AnttpURLLoader(
      mojo::PendingRemote<network::mojom::URLLoaderFactory> network_factory,
      mojo::PendingReceiver<network::mojom::URLLoader> loader_receiver,
      int32_t request_id,
      uint32_t options,
      network::ResourceRequest transport_request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
      base::RepeatingClosure on_api_refused)
      : network_factory_(std::move(network_factory)),
        receiver_(this, std::move(loader_receiver)),
        client_(std::move(client)),
        request_id_(request_id),
        options_(options),
        request_(std::move(transport_request)),
        traffic_annotation_(traffic_annotation),
        on_api_refused_(std::move(on_api_refused)) {
    receiver_.set_disconnect_handler(
        base::BindOnce(&AnttpURLLoader::Destroy, base::Unretained(this)));
    client_.set_disconnect_handler(
        base::BindOnce(&AnttpURLLoader::Destroy, base::Unretained(this)));
    StartNetworkRequest();
  }

  AnttpURLLoader(const AnttpURLLoader&) = delete;
  AnttpURLLoader& operator=(const AnttpURLLoader&) = delete;

 private:
  ~AnttpURLLoader() override = default;

  void Destroy() { delete this; }

  void StartNetworkRequest() {
    network_loader_.reset();
    network_client_receiver_.reset();
    network_factory_->CreateLoaderAndStart(
        network_loader_.BindNewPipeAndPassReceiver(), request_id_, options_,
        request_, network_client_receiver_.BindNewPipeAndPassRemote(),
        traffic_annotation_);
    network_client_receiver_.set_disconnect_handler(base::BindOnce(
        &AnttpURLLoader::OnNetworkDisconnect, base::Unretained(this)));
  }

  void OnNetworkDisconnect() {
    if (!completed_) {
      Fail(net::ERR_FAILED);
    }
  }

  void Fail(net::Error error) {
    completed_ = true;
    network_loader_.reset();
    network_client_receiver_.reset();
    client_->OnComplete(network::URLLoaderCompletionStatus(error));
  }

  // network::mojom::URLLoader:
  void FollowRedirect(
      network::HttpRequestHeadersUpdateParams headers_update_params,
      const std::optional<GURL>& new_url) override {
    if (!pending_redirect_) {
      return;
    }
    const net::RedirectInfo redirect = *std::exchange(pending_redirect_, {});
    if (++redirect_count_ > kMaxRedirects) {
      Fail(net::ERR_TOO_MANY_REDIRECTS);
      return;
    }

    bool should_clear_upload = false;
    net::RedirectUtil::UpdateHttpRequest(
        request_.url, request_.method, redirect,
        headers_update_params.removed_headers,
        headers_update_params.modified_headers, &request_.headers,
        &should_clear_upload);
    request_.cors_exempt_headers.MergeFrom(
        headers_update_params.modified_cors_exempt_headers);

    request_.url =
        ToTransportURL(new_url.value_or(ToAnttpRedirectURL(redirect.new_url)));
    request_.method = redirect.new_method;
    request_.site_for_cookies = redirect.new_site_for_cookies;
    request_.referrer = GURL(redirect.new_referrer);
    request_.referrer_policy = redirect.new_referrer_policy;
    if (should_clear_upload) {
      request_.request_body = nullptr;
    }
    if (!request_.navigation_redirect_chain.empty()) {
      request_.navigation_redirect_chain.push_back(request_.url);
    }
    if (request_.trusted_params) {
      net::IsolationInfo& isolation_info =
          request_.trusted_params->isolation_info;
      if (!isolation_info.IsEmpty() &&
          isolation_info.request_type() !=
              net::IsolationInfo::RequestType::kOther) {
        isolation_info = isolation_info.CreateForRedirect(
            url::Origin::Create(request_.url),
            request_.update_first_party_url_on_redirect);
      }
    }
    StartNetworkRequest();
  }

  void SetPriority(net::RequestPriority priority,
                   int32_t intra_priority_value) override {
    if (network_loader_) {
      network_loader_->SetPriority(priority, intra_priority_value);
    }
  }

  // network::mojom::URLLoaderClient:
  void OnReceiveEarlyHints(network::mojom::EarlyHintsPtr early_hints) override {
    client_->OnReceiveEarlyHints(std::move(early_hints));
  }

  void OnReceiveResponse(
      network::mojom::URLResponseHeadPtr head,
      mojo::ScopedDataPipeConsumerHandle body,
      std::optional<mojo_base::BigBuffer> cached_metadata) override {
    client_->OnReceiveResponse(std::move(head), std::move(body),
                               std::move(cached_metadata));
  }

  void OnReceiveRedirect(const net::RedirectInfo& redirect_info,
                         network::mojom::URLResponseHeadPtr head) override {
    pending_redirect_ = redirect_info;
    net::RedirectInfo client_info = redirect_info;
    client_info.new_url = ToAnttpRedirectURL(redirect_info.new_url);
    client_info.new_site_for_cookies =
        ToAnttpSiteForCookies(redirect_info.new_site_for_cookies);
    if (!redirect_info.new_referrer.empty()) {
      client_info.new_referrer =
          ToAnttpRedirectURL(GURL(redirect_info.new_referrer)).spec();
    }
    client_->OnReceiveRedirect(client_info, std::move(head));
  }

  void OnUploadProgress(int64_t current_position,
                        int64_t total_size,
                        OnUploadProgressCallback callback) override {
    client_->OnUploadProgress(current_position, total_size,
                              std::move(callback));
  }

  void OnTransferSizeUpdated(int32_t transfer_size_diff) override {
    client_->OnTransferSizeUpdated(transfer_size_diff);
  }

  void OnComplete(const network::URLLoaderCompletionStatus& status) override {
    completed_ = true;
    // Other failures can look the same as a refusal, so this is only a hint.
    if (on_api_refused_ && IsRefusal(status) &&
        request_.url.host() == kRestApiHost) {
      on_api_refused_.Run();
    }
    client_->OnComplete(status);
  }

  mojo::Remote<network::mojom::URLLoaderFactory> network_factory_;
  mojo::Receiver<network::mojom::URLLoader> receiver_;
  mojo::Remote<network::mojom::URLLoaderClient> client_;
  mojo::Remote<network::mojom::URLLoader> network_loader_;
  mojo::Receiver<network::mojom::URLLoaderClient> network_client_receiver_{
      this};

  const int32_t request_id_;
  const uint32_t options_;
  network::ResourceRequest request_;  // Always in transport (http) form.
  const net::MutableNetworkTrafficAnnotationTag traffic_annotation_;
  const base::RepeatingClosure on_api_refused_;

  std::optional<net::RedirectInfo> pending_redirect_;  // Transport form.
  int redirect_count_ = 0;
  bool completed_ = false;
};

}  // namespace

net::IsolationInfo ToTransportIsolationInfo(const net::IsolationInfo& info) {
  if (info.IsEmpty()) {
    return info;
  }
  const url::Origin top_frame = ToTransportOrigin(*info.top_frame_origin());
  const url::Origin frame =
      info.frame_origin() ? ToTransportOrigin(*info.frame_origin()) : top_frame;
  return net::IsolationInfo::Create(
      info.request_type(), top_frame, frame,
      ToTransportSiteForCookies(info.site_for_cookies()), info.nonce(),
      info.GetNetworkIsolationPartition(), info.frame_ancestor_relation());
}

void ToTransportRequest(network::ResourceRequest& request) {
  request.url = ToTransportURL(request.url);
  request.site_for_cookies =
      ToTransportSiteForCookies(request.site_for_cookies);
  request.request_initiator = ToTransportOrigin(request.request_initiator);
  request.isolated_world_origin =
      ToTransportOrigin(request.isolated_world_origin);
  request.referrer = ToTransportURL(request.referrer);
  for (GURL& url : request.navigation_redirect_chain) {
    url = ToTransportURL(url);
  }
  if (std::optional<std::string> origin =
          request.headers.GetHeader(net::HttpRequestHeaders::kOrigin)) {
    const GURL origin_url(*origin);
    if (IsAnttpURL(origin_url)) {
      request.headers.SetHeader(
          net::HttpRequestHeaders::kOrigin,
          ToTransportOrigin(url::Origin::Create(origin_url)).Serialize());
    }
  }
  if (request.trusted_params) {
    request.trusted_params->isolation_info =
        ToTransportIsolationInfo(request.trusted_params->isolation_info);
  }
}

AnttpURLLoaderFactory::RendererClient::RendererClient() = default;
AnttpURLLoaderFactory::RendererClient::RendererClient(RendererClient&&) =
    default;
AnttpURLLoaderFactory::RendererClient&
AnttpURLLoaderFactory::RendererClient::operator=(RendererClient&&) = default;
AnttpURLLoaderFactory::RendererClient::~RendererClient() = default;

// static
mojo::PendingRemote<network::mojom::URLLoaderFactory>
AnttpURLLoaderFactory::Create(
    mojo::PendingRemote<network::mojom::URLLoaderFactory> network_factory,
    std::optional<RendererClient> renderer_client) {
  mojo::PendingRemote<network::mojom::URLLoaderFactory> remote;
  base::MakeSelfDeleting<AnttpURLLoaderFactory>(
      std::move(network_factory), std::move(renderer_client),
      remote.InitWithNewPipeAndPassReceiver());
  return remote;
}

AnttpURLLoaderFactory::AnttpURLLoaderFactory(
    mojo::PendingRemote<network::mojom::URLLoaderFactory> network_factory,
    std::optional<RendererClient> renderer_client,
    mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver,
    base::SelfDeletingPassKey key)
    : network::SelfDeletingURLLoaderFactory(std::move(receiver), key),
      network_factory_(std::move(network_factory)),
      renderer_client_(std::move(renderer_client)) {}

AnttpURLLoaderFactory::~AnttpURLLoaderFactory() = default;

void AnttpURLLoaderFactory::CreateLoaderAndStart(
    mojo::PendingReceiver<network::mojom::URLLoader> loader,
    int32_t request_id,
    uint32_t options,
    const network::ResourceRequest& request,
    mojo::PendingRemote<network::mojom::URLLoaderClient> client,
    const net::MutableNetworkTrafficAnnotationTag& traffic_annotation) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  auto fail = [&](net::Error error) {
    mojo::Remote<network::mojom::URLLoaderClient>(std::move(client))
        ->OnComplete(network::URLLoaderCompletionStatus(error));
  };
  if (!IsAnttpURL(request.url)) {
    fail(net::ERR_UNKNOWN_URL_SCHEME);
    return;
  }

  network::ResourceRequest transport_request = request;
  if (renderer_client_) {
    // The network factory is trusted, so enforce here what the network
    // service would enforce for a renderer's own factory.
    if (request.trusted_params) {
      ReportBadMessage("anttp: renderer request with trusted params");
      return;
    }
    if (request.request_initiator != renderer_client_->initiator) {
      fail(net::ERR_ACCESS_DENIED);
      return;
    }
    std::optional<net::IsolationInfo> isolation_info =
        renderer_client_->get_isolation_info.Run();
    if (!isolation_info) {
      fail(net::ERR_ABORTED);  // The frame is gone.
      return;
    }
    transport_request.trusted_params.emplace();
    transport_request.trusted_params->isolation_info =
        std::move(*isolation_info);
  }
  ToTransportRequest(transport_request);

  mojo::PendingRemote<network::mojom::URLLoaderFactory> network_factory;
  network_factory_->Clone(network_factory.InitWithNewPipeAndPassReceiver());
  // Owns itself; deleted when either end disconnects.
  new AnttpURLLoader(std::move(network_factory), std::move(loader), request_id,
                     options, std::move(transport_request), std::move(client),
                     traffic_annotation,
                     renderer_client_ ? renderer_client_->on_api_refused
                                      : base::RepeatingClosure());
}

}  // namespace anttp
