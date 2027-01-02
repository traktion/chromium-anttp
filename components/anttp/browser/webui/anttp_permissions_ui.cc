// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/webui/anttp_permissions_ui.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/numerics/safe_conversions.h"
#include "base/types/expected.h"
#include "components/anttp/browser/anttp_admin.h"
#include "components/anttp/browser/anttp_admin_service.h"
#include "components/anttp/common/anttp_constants.h"
#include "components/grit/anttp_permissions_resources.h"
#include "components/grit/anttp_permissions_resources_map.h"
#include "components/grit/anttp_webui_shared_resources.h"
#include "components/grit/anttp_webui_shared_resources_map.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_browser_interface_broker_registry.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/browser/webui_config.h"
#include "content/public/browser/webui_config_map.h"
#include "content/public/common/url_constants.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "ui/webui/webui_util.h"

namespace anttp {

namespace {

class AnttpPermissionsUIConfig
    : public content::DefaultWebUIConfig<AnttpPermissionsUI> {
 public:
  AnttpPermissionsUIConfig()
      : DefaultWebUIConfig(content::kChromeUIScheme, kPermissionsPageHost) {}
};

std::string ErrorText(const AdminError& error) {
  switch (error.kind) {
    case AdminError::Kind::kUnavailable:
      return "Can't reach AntTP. Check that it is running, with "
             "--app-permissions.";
    case AdminError::Kind::kUnauthorized:
      return "AntTP didn't accept the browser's admin token. Check that they "
             "use the same token file.";
    case AdminError::Kind::kRejected:
      return error.message.empty() ? "AntTP couldn't do it."
                                   : "AntTP's reason: " + error.message;
  }
}

mojom::AppState ToMojom(WritePermission write) {
  switch (write) {
    case WritePermission::kUndecided:
      return mojom::AppState::kUndecided;
    case WritePermission::kAllowed:
      return mojom::AppState::kAllowed;
    case WritePermission::kBlocked:
      return mojom::AppState::kBlocked;
  }
}

void ReturnApps(
    AnttpPermissionsUI::ListAppsCallback callback,
    base::expected<std::vector<AppSettings>, AdminError> settings) {
  if (!settings.has_value()) {
    std::move(callback).Run(std::nullopt, ErrorText(settings.error()));
    return;
  }
  std::vector<mojom::AppPtr> apps;
  for (const AppSettings& app : *settings) {
    std::optional<uint32_t> expires_in;
    if (app.expires_in) {
      expires_in = base::saturated_cast<uint32_t>(app.expires_in->InSeconds());
    }
    apps.push_back(mojom::App::New(app.origin, ToMojom(app.write), expires_in,
                                   IsSharedOrigin(app.origin)));
  }
  std::move(callback).Run(std::move(apps), std::string());
}

void ReturnError(base::OnceCallback<void(const std::string&)> callback,
                 base::expected<AppSettings, AdminError> settings) {
  std::move(callback).Run(settings.has_value() ? std::string()
                                               : ErrorText(settings.error()));
}

// Mojo expects an answer even if the profile's service goes away first.
base::OnceCallback<void(const std::string&)> OrFail(
    base::OnceCallback<void(const std::string&)> callback) {
  return mojo::WrapCallbackWithDefaultInvokeIfNotRun(std::move(callback),
                                                     std::string("Closed."));
}

}  // namespace

// static
void AnttpPermissionsUI::Register() {
  content::WebUIConfigMap::GetInstance().AddWebUIConfig(
      std::make_unique<AnttpPermissionsUIConfig>());
  // Only this page can ask for the interface.
  content::WebUIBrowserInterfaceBrokerRegistry::GetTrustedRegistry()
      .ForWebUI<AnttpPermissionsUI>()
      .Add<mojom::PermissionsPageHandler>();
}

AnttpPermissionsUI::AnttpPermissionsUI(content::WebUI* web_ui)
    : ui::MojoWebUIController(web_ui) {
  content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
      web_ui->GetWebContents()->GetBrowserContext(), kPermissionsPageHost);
  webui::SetupWebUIDataSource(source, kAnttpPermissionsResources,
                              IDR_ANTTP_PERMISSIONS_PERMISSIONS_HTML);
  source->AddResourcePaths(kAnttpWebuiSharedResources);
}

AnttpPermissionsUI::~AnttpPermissionsUI() = default;

void AnttpPermissionsUI::BindInterface(
    mojo::PendingReceiver<mojom::PermissionsPageHandler> receiver) {
  receiver_.reset();  // The page may have been reloaded.
  receiver_.Bind(std::move(receiver));
}

void AnttpPermissionsUI::ListApps(ListAppsCallback callback) {
  service().admin().ListApps(base::BindOnce(
      &ReturnApps,
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(
          std::move(callback), std::optional<std::vector<mojom::AppPtr>>(),
          std::string("Closed."))));
}

void AnttpPermissionsUI::AllowApp(const std::string& origin,
                                  bool for_limited_time,
                                  AllowAppCallback callback) {
  service().admin().AllowApp(
      origin,
      for_limited_time || IsSharedOrigin(origin)
          ? std::make_optional(kLimitedPermission)
          : std::nullopt,
      base::BindOnce(&ReturnError, OrFail(std::move(callback))));
}

void AnttpPermissionsUI::BlockApp(const std::string& origin,
                                  BlockAppCallback callback) {
  service().admin().BlockApp(
      origin, base::BindOnce(&ReturnError, OrFail(std::move(callback))));
}

void AnttpPermissionsUI::RemoveApp(const std::string& origin,
                                   RemoveAppCallback callback) {
  // Or a prompt that was dismissed before would keep the browser from asking.
  service().prompter().ForgetDismissal(origin);
  service().admin().RemoveApp(
      origin, base::BindOnce(&ReturnError, OrFail(std::move(callback))));
}

AnttpAdminService& AnttpPermissionsUI::service() {
  return AnttpAdminService::GetOrCreate(
      web_ui()->GetWebContents()->GetBrowserContext());
}

WEB_UI_CONTROLLER_TYPE_IMPL(AnttpPermissionsUI)

}  // namespace anttp
