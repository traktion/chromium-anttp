// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/anttp_admin_service.h"

#include <utility>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "components/anttp/browser/anttp_admin_client.h"
#include "components/anttp/browser/anttp_direct_network.h"
#include "content/public/browser/browser_context.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"

namespace anttp {

namespace {
const char kUserDataKey[] = "anttp_admin_service";
}  // namespace

// static
AnttpAdminService& AnttpAdminService::GetOrCreate(
    content::BrowserContext* context) {
  auto* service =
      static_cast<AnttpAdminService*>(context->GetUserData(kUserDataKey));
  if (!service) {
    auto owned =
        std::make_unique<AnttpAdminService>(std::make_unique<AnttpAdminClient>(
            AnttpAdminClient::Config::FromCommandLine(
                *base::CommandLine::ForCurrentProcess()),
            base::BindRepeating(
                &AnttpDirectNetwork::GetFactory,
                base::Owned(std::make_unique<AnttpDirectNetwork>()))));
    service = owned.get();
    context->SetUserData(kUserDataKey, std::move(owned));
  }
  return *service;
}

AnttpAdminService::AnttpAdminService(std::unique_ptr<AnttpAdmin> admin)
    : admin_(std::move(admin)) {}

AnttpAdminService::~AnttpAdminService() = default;

}  // namespace anttp
