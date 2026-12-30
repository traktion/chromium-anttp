// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ANTTP_BROWSER_WEBUI_ANTTP_PERMISSIONS_UI_H_
#define COMPONENTS_ANTTP_BROWSER_WEBUI_ANTTP_PERMISSIONS_UI_H_

#include <string>

#include "components/anttp/browser/webui/anttp_permissions.mojom.h"
#include "content/public/browser/web_ui_controller.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "ui/webui/mojo_web_ui_controller.h"

namespace anttp {

class AnttpAdminService;

// chrome://permissions, where the user manages which apps may write. The admin
// API's token stays here, in the browser process.
class AnttpPermissionsUI : public ui::MojoWebUIController,
                           public mojom::PermissionsPageHandler {
 public:
  // Makes the page available. Call once at browser startup.
  static void Register();

  explicit AnttpPermissionsUI(content::WebUI* web_ui);
  AnttpPermissionsUI(const AnttpPermissionsUI&) = delete;
  AnttpPermissionsUI& operator=(const AnttpPermissionsUI&) = delete;
  ~AnttpPermissionsUI() override;

  void BindInterface(
      mojo::PendingReceiver<mojom::PermissionsPageHandler> receiver);

  // mojom::PermissionsPageHandler:
  void ListApps(ListAppsCallback callback) override;
  void AllowApp(const std::string& origin,
                bool for_limited_time,
                AllowAppCallback callback) override;
  void BlockApp(const std::string& origin, BlockAppCallback callback) override;
  void RemoveApp(const std::string& origin,
                 RemoveAppCallback callback) override;

 private:
  AnttpAdminService& service();

  mojo::Receiver<mojom::PermissionsPageHandler> receiver_{this};

  WEB_UI_CONTROLLER_TYPE_DECL();
};

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_BROWSER_WEBUI_ANTTP_PERMISSIONS_UI_H_
