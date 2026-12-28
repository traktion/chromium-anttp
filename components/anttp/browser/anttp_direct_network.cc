// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/anttp_direct_network.h"

#include <utility>

#include "content/public/browser/network_service_instance.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "net/proxy_resolution/proxy_config_with_annotation.h"
#include "services/cert_verifier/public/mojom/cert_verifier_service_factory.mojom.h"
#include "services/network/public/cpp/originating_process_id.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"

namespace anttp {

AnttpDirectNetwork::AnttpDirectNetwork() = default;
AnttpDirectNetwork::~AnttpDirectNetwork() = default;

scoped_refptr<network::SharedURLLoaderFactory>
AnttpDirectNetwork::GetFactory() {
  if (!context_ || !context_.is_connected()) {
    context_.reset();
    auto params = network::mojom::NetworkContextParams::New();
    params->initial_proxy_config =
        net::ProxyConfigWithAnnotation::CreateDirect();
    params->http_cache_enabled = false;
    params->cert_verifier_params = content::GetCertVerifierParams(
        cert_verifier::mojom::CertVerifierCreationParams::New());
    content::CreateNetworkContextInNetworkService(
        context_.BindNewPipeAndPassReceiver(), std::move(params));
  }

  auto factory_params = network::mojom::URLLoaderFactoryParams::New();
  factory_params->process_id = network::OriginatingProcessId::browser();
  factory_params->is_orb_enabled = false;
  mojo::PendingRemote<network::mojom::URLLoaderFactory> factory;
  context_->CreateURLLoaderFactory(factory.InitWithNewPipeAndPassReceiver(),
                                   std::move(factory_params));
  return base::MakeRefCounted<network::WrapperSharedURLLoaderFactory>(
      std::move(factory));
}

}  // namespace anttp
