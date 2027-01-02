// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/webui/anttp_contacts_ui.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/types/expected.h"
#include "components/anttp/browser/anttp_admin.h"
#include "components/anttp/browser/anttp_admin_service.h"
#include "components/anttp/browser/anttp_nickname_check.h"
#include "components/anttp/common/anttp_constants.h"
#include "components/grit/anttp_contacts_resources.h"
#include "components/grit/anttp_contacts_resources_map.h"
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

class AnttpContactsUIConfig
    : public content::DefaultWebUIConfig<AnttpContactsUI> {
 public:
  AnttpContactsUIConfig()
      : DefaultWebUIConfig(content::kChromeUIScheme, kContactsPageHost) {}
};

std::string ActionErrorText(const AdminError& error) {
  switch (error.kind) {
    case AdminError::Kind::kUnavailable:
      return "Can't reach AntTP. Check that it is running.";
    case AdminError::Kind::kUnauthorized:
      return "AntTP didn't accept the browser's admin token. Check that they "
             "use the same token file.";
    case AdminError::Kind::kRejected:
      return error.message.empty() ? "AntTP couldn't do it."
                                   : "AntTP's reason: " + error.message;
  }
}

mojom::ContactState ToMojom(ContactState state) {
  switch (state) {
    case ContactState::kKnown:
      return mojom::ContactState::kKnown;
    case ContactState::kBlocked:
      return mojom::ContactState::kBlocked;
  }
}

ContactState FromMojom(mojom::ContactState state) {
  switch (state) {
    case mojom::ContactState::kKnown:
      return ContactState::kKnown;
    case mojom::ContactState::kBlocked:
      return ContactState::kBlocked;
  }
}

mojom::KeyStatus ToMojom(KeyStatus status) {
  switch (status) {
    case KeyStatus::kCurrent:
      return mojom::KeyStatus::kCurrent;
    case KeyStatus::kSuperseded:
      return mojom::KeyStatus::kSuperseded;
    case KeyStatus::kCompromised:
      return mojom::KeyStatus::kCompromised;
    case KeyStatus::kUnresolved:
      return mojom::KeyStatus::kUnresolved;
  }
}

mojom::ContactsConnectionState ToMojom(AnttpContactsCache::Status status) {
  switch (status) {
    case AnttpContactsCache::Status::kLoading:
      return mojom::ContactsConnectionState::kLoading;
    case AnttpContactsCache::Status::kConnected:
      return mojom::ContactsConnectionState::kConnected;
    case AnttpContactsCache::Status::kUnavailable:
      return mojom::ContactsConnectionState::kUnavailable;
    case AnttpContactsCache::Status::kUnauthorized:
      return mojom::ContactsConnectionState::kUnauthorized;
    case AnttpContactsCache::Status::kError:
      return mojom::ContactsConnectionState::kError;
  }
}

mojom::ContactPtr ToMojom(const Contact& contact) {
  std::vector<mojom::ClaimPtr> claims;
  claims.reserve(contact.claims.size());
  for (const auto& [key, value] : contact.claims) {
    claims.push_back(mojom::Claim::New(key, value));
  }
  return mojom::Contact::New(
      contact.identity, contact.nickname, ToMojom(contact.state), contact.notes,
      contact.created.InMillisecondsFSinceUnixEpoch(),
      contact.updated.InMillisecondsFSinceUnixEpoch(), contact.public_key,
      contact.head, ToMojom(contact.key_status), std::move(claims),
      contact.resolved.InMillisecondsFSinceUnixEpoch());
}

void ReturnAddContact(AnttpContactsUI::AddContactCallback callback,
                      base::expected<Contact, AdminError> result) {
  if (!result.has_value()) {
    std::move(callback).Run(nullptr, ActionErrorText(result.error()),
                            result.error().conflict_identity);
    return;
  }
  std::move(callback).Run(ToMojom(*result), std::string(), std::nullopt);
}

void ReturnContact(base::OnceCallback<void(mojom::ContactPtr,
                                           const std::string&)> callback,
                   base::expected<Contact, AdminError> result) {
  if (!result.has_value()) {
    std::move(callback).Run(nullptr, ActionErrorText(result.error()));
    return;
  }
  std::move(callback).Run(ToMojom(*result), std::string());
}

void ReturnRemoveContact(AnttpContactsUI::RemoveContactCallback callback,
                         base::expected<Contact, AdminError> result) {
  std::move(callback).Run(result.has_value() ? std::string()
                                             : ActionErrorText(result.error()));
}

}  // namespace

// static
void AnttpContactsUI::Register() {
  content::WebUIConfigMap::GetInstance().AddWebUIConfig(
      std::make_unique<AnttpContactsUIConfig>());
  // Only this page can ask for the interface.
  content::WebUIBrowserInterfaceBrokerRegistry::GetTrustedRegistry()
      .ForWebUI<AnttpContactsUI>()
      .Add<mojom::ContactsPageHandlerFactory>();
}

AnttpContactsUI::AnttpContactsUI(content::WebUI* web_ui)
    : ui::MojoWebUIController(web_ui) {
  content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
      web_ui->GetWebContents()->GetBrowserContext(), kContactsPageHost);
  webui::SetupWebUIDataSource(source, kAnttpContactsResources,
                              IDR_ANTTP_CONTACTS_CONTACTS_HTML);
  source->AddResourcePaths(kAnttpWebuiSharedResources);
}

AnttpContactsUI::~AnttpContactsUI() = default;

void AnttpContactsUI::BindInterface(
    mojo::PendingReceiver<mojom::ContactsPageHandlerFactory> receiver) {
  factory_receiver_.reset();  // The page may have been reloaded.
  factory_receiver_.Bind(std::move(receiver));
}

void AnttpContactsUI::CreatePageHandler(
    mojo::PendingRemote<mojom::ContactsPage> page,
    mojo::PendingReceiver<mojom::ContactsPageHandler> handler) {
  handler_receiver_.reset();
  page_.reset();
  page_.Bind(std::move(page));
  handler_receiver_.Bind(std::move(handler));

  AnttpContactsCache& cache = service().contacts();
  if (!observation_.IsObserving()) {
    observation_.Observe(&cache);
  }
  cache.RetryNow();
  PushContactsState();
}

void AnttpContactsUI::AddContact(mojom::NewContactPtr contact,
                                 AddContactCallback callback) {
  NewContact request;
  request.address = std::move(contact->address);
  request.nickname = std::move(contact->nickname);
  request.state = FromMojom(contact->state);
  request.notes = std::move(contact->notes);
  service().admin().AddContact(
      std::move(request),
      base::BindOnce(&ReturnAddContact,
                     mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                         std::move(callback), mojom::ContactPtr(),
                         std::string("Closed."),
                         std::optional<std::string>())));
}

void AnttpContactsUI::UpdateContact(mojom::ContactUpdatePtr update,
                                    UpdateContactCallback callback) {
  ContactUpdate request;
  request.identity = std::move(update->identity);
  request.nickname = std::move(update->nickname);
  if (update->state) {
    request.state = FromMojom(*update->state);
  }
  request.notes = std::move(update->notes);
  service().admin().UpdateContact(
      std::move(request),
      base::BindOnce(&ReturnContact,
                     mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                         std::move(callback), mojom::ContactPtr(),
                         std::string("Closed."))));
}

void AnttpContactsUI::RemoveContact(const std::string& identity,
                                    RemoveContactCallback callback) {
  service().admin().RemoveContact(
      identity, base::BindOnce(&ReturnRemoveContact,
                               mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                                   std::move(callback),
                                   std::string("Closed."))));
}

void AnttpContactsUI::RefreshContact(const std::string& identity,
                                     RefreshContactCallback callback) {
  service().admin().RefreshContact(
      identity,
      base::BindOnce(&ReturnContact,
                     mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                         std::move(callback), mojom::ContactPtr(),
                         std::string("Closed."))));
}

void AnttpContactsUI::RefreshAllContacts(RefreshAllContactsCallback callback) {
  auto wrapped = mojo::WrapCallbackWithDefaultInvokeIfNotRun(
      std::move(callback), std::vector<mojom::FailedRefreshPtr>(),
      std::string("Closed."));
  service().admin().RefreshAllContacts(base::BindOnce(
      [](base::WeakPtr<AnttpContactsUI> self,
         RefreshAllContactsCallback callback,
         base::expected<RefreshedContacts, AdminError> result) {
        if (!result.has_value()) {
          std::move(callback).Run({}, ActionErrorText(result.error()));
          return;
        }
        std::vector<mojom::FailedRefreshPtr> failed;
        failed.reserve(result->failed.size());
        for (const FailedRefresh& item : result->failed) {
          failed.push_back(mojom::FailedRefresh::New(item.identity, item.error));
        }
        if (self) {
          self->service().contacts().ApplyContactList(std::move(result->list));
        }
        std::move(callback).Run(std::move(failed), std::string());
      },
      weak_factory_.GetWeakPtr(), std::move(wrapped)));
}

void AnttpContactsUI::CheckNickname(
    const std::string& nickname,
    const std::optional<std::string>& exclude_identity,
    CheckNicknameCallback callback) {
  std::vector<SimilarContact> similar = FindSimilarNicknames(
      nickname, service().contacts().contacts(),
      exclude_identity ? std::string_view(*exclude_identity)
                       : std::string_view());
  std::vector<mojom::NicknameMatchPtr> matches;
  matches.reserve(similar.size());
  for (const SimilarContact& match : similar) {
    matches.push_back(mojom::NicknameMatch::New(match.identity, match.nickname,
                                                match.is_exact));
  }
  std::move(callback).Run(std::move(matches));
}

void AnttpContactsUI::OnContactsChanged() {
  PushContactsState();
}

AnttpAdminService& AnttpContactsUI::service() {
  return AnttpAdminService::GetOrCreate(
      web_ui()->GetWebContents()->GetBrowserContext());
}

void AnttpContactsUI::PushContactsState() {
  if (!page_.is_bound()) {
    return;
  }
  const AnttpContactsCache& cache = service().contacts();
  std::vector<mojom::ContactPtr> contacts;
  contacts.reserve(cache.contacts().size());
  for (const Contact& contact : cache.contacts()) {
    contacts.push_back(ToMojom(contact));
  }
  page_->OnContactsUpdated(std::move(contacts), ToMojom(cache.status()),
                           cache.error_message());
}

WEB_UI_CONTROLLER_TYPE_IMPL(AnttpContactsUI)

}  // namespace anttp
