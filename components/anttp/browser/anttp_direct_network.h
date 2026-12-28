// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ANTTP_BROWSER_ANTTP_DIRECT_NETWORK_H_
#define COMPONENTS_ANTTP_BROWSER_ANTTP_DIRECT_NETWORK_H_

#include "base/memory/scoped_refptr.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/network/public/mojom/network_context.mojom.h"

namespace network {
class SharedURLLoaderFactory;
}  // namespace network

namespace anttp {

// A network context that never uses a proxy, for calls from the browser
// process to AntTP's admin port. It shares no cookies or cache with a profile,
// and must never be given to a renderer.
class AnttpDirectNetwork {
 public:
  AnttpDirectNetwork();
  AnttpDirectNetwork(const AnttpDirectNetwork&) = delete;
  AnttpDirectNetwork& operator=(const AnttpDirectNetwork&) = delete;
  ~AnttpDirectNetwork();

  // Connects on first use, and again if the network service has restarted.
  scoped_refptr<network::SharedURLLoaderFactory> GetFactory();

 private:
  mojo::Remote<network::mojom::NetworkContext> context_;
};

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_BROWSER_ANTTP_DIRECT_NETWORK_H_
