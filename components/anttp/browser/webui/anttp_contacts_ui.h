// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ANTTP_BROWSER_WEBUI_ANTTP_CONTACTS_UI_H_
#define COMPONENTS_ANTTP_BROWSER_WEBUI_ANTTP_CONTACTS_UI_H_

#include <optional>
#include <string>

#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "components/anttp/browser/anttp_contacts_cache.h"
#include "components/anttp/browser/webui/anttp_contacts.mojom.h"
#include "content/public/browser/web_ui_controller.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "ui/webui/mojo_web_ui_controller.h"

namespace anttp {

class AnttpAdminService;

// chrome://contacts, where the user sees and manages known and blocked
// identities. The admin API's token stays here, in the browser process.
class AnttpContactsUI : public ui::MojoWebUIController,
                        public mojom::ContactsPageHandlerFactory,
                        public mojom::ContactsPageHandler,
                        public AnttpContactsCache::Observer {
 public:
  // Makes the page available. Call once at browser startup.
  static void Register();

  explicit AnttpContactsUI(content::WebUI* web_ui);
  AnttpContactsUI(const AnttpContactsUI&) = delete;
  AnttpContactsUI& operator=(const AnttpContactsUI&) = delete;
  ~AnttpContactsUI() override;

  void BindInterface(
      mojo::PendingReceiver<mojom::ContactsPageHandlerFactory> receiver);

  // mojom::ContactsPageHandlerFactory:
  void CreatePageHandler(
      mojo::PendingRemote<mojom::ContactsPage> page,
      mojo::PendingReceiver<mojom::ContactsPageHandler> handler) override;

  // mojom::ContactsPageHandler:
  void AddContact(mojom::NewContactPtr contact,
                  AddContactCallback callback) override;
  void UpdateContact(mojom::ContactUpdatePtr update,
                     UpdateContactCallback callback) override;
  void RemoveContact(const std::string& identity,
                     RemoveContactCallback callback) override;
  void RefreshContact(const std::string& identity,
                      RefreshContactCallback callback) override;
  void RefreshAllContacts(RefreshAllContactsCallback callback) override;
  void CheckNickname(const std::string& nickname,
                     const std::optional<std::string>& exclude_identity,
                     CheckNicknameCallback callback) override;

  // AnttpContactsCache::Observer:
  void OnContactsChanged() override;

 private:
  AnttpAdminService& service();
  void PushContactsState();

  mojo::Receiver<mojom::ContactsPageHandlerFactory> factory_receiver_{this};
  mojo::Receiver<mojom::ContactsPageHandler> handler_receiver_{this};
  mojo::Remote<mojom::ContactsPage> page_;
  base::ScopedObservation<AnttpContactsCache, AnttpContactsCache::Observer>
      observation_{this};
  base::WeakPtrFactory<AnttpContactsUI> weak_factory_{this};

  WEB_UI_CONTROLLER_TYPE_DECL();
};

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_BROWSER_WEBUI_ANTTP_CONTACTS_UI_H_
