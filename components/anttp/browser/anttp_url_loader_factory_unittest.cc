// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/anttp_url_loader_factory.h"

#include <memory>
#include <string>
#include <utility>

#include "base/run_loop.h"
#include "base/test/task_environment.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/http/http_status_code.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_client.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/url_util.h"

namespace anttp {
namespace {

// The network side is a TestURLLoaderFactory standing in for the network
// service (and the AntTP proxy behind it), so the test sees exactly which
// http:// URLs would be sent to the proxy.
class AnttpURLLoaderFactoryTest : public testing::Test {
 protected:
  void SetUp() override {
    // As RegisterSchemes() does it.
    url::AddStandardScheme("anttp", url::SCHEME_WITH_HOST);
    mojo::PendingRemote<network::mojom::URLLoaderFactory> network;
    network_.Clone(network.InitWithNewPipeAndPassReceiver());
    factory_.Bind(AnttpURLLoaderFactory::Create(std::move(network)));
  }

  // Starts a request for `url` and waits until it reaches the network.
  void Start(const GURL& url) {
    network::ResourceRequest request;
    request.url = url;
    request.method = "GET";
    factory_->CreateLoaderAndStart(
        loader_.BindNewPipeAndPassReceiver(), /*request_id=*/0,
        /*options=*/0, request, client_.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
    factory_.FlushForTesting();
    base::RunLoop().RunUntilIdle();
  }

  // The URL of the `index`th request sent to the network.
  GURL NetworkURL(size_t index) {
    network::TestURLLoaderFactory::PendingRequest* pending =
        network_.GetPendingRequest(index);
    return pending ? pending->request.url : GURL();
  }

  // Has the network answer the latest request with a 302 to `location`, and
  // returns the URL the client was told to follow.
  GURL Redirect(const GURL& location) {
    network::TestURLLoaderFactory::PendingRequest* pending =
        network_.GetPendingRequest(network_.pending_requests()->size() - 1);
    net::RedirectInfo info;
    info.status_code = net::HTTP_FOUND;
    info.new_method = "GET";
    info.new_url = location;
    pending->client->OnReceiveRedirect(info,
                                       network::mojom::URLResponseHead::New());
    client_.RunUntilRedirectReceived();
    return client_.redirect_info().new_url;
  }

  void FollowRedirect() {
    client_.ClearHasReceivedRedirect();
    loader_->FollowRedirect({}, std::nullopt);
    loader_.FlushForTesting();
    base::RunLoop().RunUntilIdle();
  }

  base::test::TaskEnvironment task_environment_;
  url::ScopedSchemeRegistryForTests registry_;
  network::TestURLLoaderFactory network_;
  mojo::Remote<network::mojom::URLLoaderFactory> factory_;
  mojo::Remote<network::mojom::URLLoader> loader_;
  network::TestURLLoaderClient client_;
};

TEST_F(AnttpURLLoaderFactoryTest, SendsAnttpAsHttp) {
  Start(GURL("anttp://example/a?b"));
  EXPECT_EQ(GURL("http://example/a?b"), NetworkURL(0));
}

// The port and user info are dropped when the anttp:// URL is parsed, so they
// never reach the proxy.
TEST_F(AnttpURLLoaderFactoryTest, PortNeverReachesNetwork) {
  Start(GURL("anttp://user:pass@example:8080/a"));
  EXPECT_EQ(GURL("http://example/a"), NetworkURL(0));
}

TEST_F(AnttpURLLoaderFactoryTest, RedirectDropsPort) {
  Start(GURL("anttp://example/"));
  EXPECT_EQ(GURL("anttp://example/p"), Redirect(GURL("https://example:444/p")));
  FollowRedirect();
  EXPECT_EQ(GURL("http://example/p"), NetworkURL(1));
}

// AntTP's own pages stay on http:// with their port, as ShouldRedirectToAnttp()
// leaves them.
TEST_F(AnttpURLLoaderFactoryTest, LoopbackRedirectKeepsUrl) {
  Start(GURL("anttp://example/"));
  const GURL loopback("http://localhost:18888/swagger-ui/");
  EXPECT_EQ(loopback, Redirect(loopback));
  FollowRedirect();
  EXPECT_EQ(loopback, NetworkURL(1));
}

TEST_F(AnttpURLLoaderFactoryTest, RejectsOtherSchemes) {
  Start(GURL("http://example/"));
  client_.RunUntilComplete();
  EXPECT_EQ(net::ERR_UNKNOWN_URL_SCHEME,
            client_.completion_status().error_code);
  EXPECT_EQ(0, network_.NumPending());
}

}  // namespace
}  // namespace anttp
