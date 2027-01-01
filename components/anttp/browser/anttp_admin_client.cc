// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/anttp_admin_client.h"

#include <cmath>
#include <utility>

#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "components/anttp/common/anttp_constants.h"
#include "net/base/load_flags.h"
#include "net/base/url_util.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "net/http/http_util.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_MAC)
#include "base/environment.h"
#endif

namespace anttp {

namespace {

constexpr size_t kMaxTokenSize = 1024;
constexpr size_t kMaxResponseSize = 4 * 1024 * 1024;
// Allowing an app or looking up an identity uses the network, which can be
// slow.
constexpr base::TimeDelta kTimeout = base::Seconds(30);
// AntTP's GET /contacts?after=<rev> long-poll holds for up to 25 seconds.
constexpr base::TimeDelta kWatchTimeout = base::Seconds(35);
// Refreshing all contacts may look up many identities in parallel.
constexpr base::TimeDelta kRefreshAllTimeout = base::Seconds(60);

constexpr net::NetworkTrafficAnnotationTag kTrafficAnnotation =
    net::DefineNetworkTrafficAnnotation("anttp_admin", R"(
        semantics {
          sender: "AntTP admin client"
          description:
            "Talks to the AntTP proxy's private admin API on this computer to "
            "manage app write permissions and the user's contacts."
          trigger:
            "Browser startup, an app write refusal, or user actions on "
            "chrome://permissions or chrome://contacts."
          data: "App origins, contacts, the user's choices and AntTP's token."
          destination: LOCAL
        }
        policy {
          cookies_allowed: NO
          setting: "Uses AntTP's local admin API on loopback only."
          policy_exception_justification: "Never leaves this computer."
        })");

// Where AntTP writes its token unless told otherwise. Must match
// get_default_admin_token_file() in AntTP.
base::FilePath DefaultTokenFile() {
  base::FilePath data_directory;
#if BUILDFLAG(IS_WIN)
  base::PathService::Get(base::DIR_LOCAL_APP_DATA, &data_directory);
#elif BUILDFLAG(IS_MAC)
  base::PathService::Get(base::DIR_APP_DATA, &data_directory);
#else
  // Not GetXDGDirectory(), so as to treat an empty variable as AntTP does.
  const std::string from_env =
      base::Environment::Create()->GetVar("XDG_DATA_HOME").value_or("");
  if (!from_env.empty()) {
    data_directory = base::FilePath(from_env);
  } else if (base::PathService::Get(base::DIR_HOME, &data_directory)) {
    data_directory = data_directory.AppendASCII(".local").AppendASCII("share");
  }
#endif
  if (data_directory.empty()) {
    return {};
  }
  return data_directory.AppendASCII("anttp").AppendASCII("admin-token");
}

// Empty if it can't be read, or isn't a token.
std::string ReadToken(const base::FilePath& path) {
  std::string token;
  if (!base::ReadFileToStringWithMaxSize(path, &token, kMaxTokenSize)) {
    return {};
  }
  token = std::string(base::TrimWhitespaceASCII(token, base::TRIM_ALL));
  // Setting a header to anything else would crash the browser.
  return net::HttpUtil::IsValidHeaderValue(token) ? token : std::string();
}

const char* ContactStateToString(ContactState state) {
  switch (state) {
    case ContactState::kKnown:
      return "known";
    case ContactState::kBlocked:
      return "blocked";
  }
}

std::optional<ContactState> ParseContactState(std::string_view state) {
  if (state == "known") {
    return ContactState::kKnown;
  }
  if (state == "blocked") {
    return ContactState::kBlocked;
  }
  return std::nullopt;
}

std::optional<KeyStatus> ParseKeyStatus(std::string_view status) {
  if (status == "current") {
    return KeyStatus::kCurrent;
  }
  if (status == "superseded") {
    return KeyStatus::kSuperseded;
  }
  if (status == "compromised") {
    return KeyStatus::kCompromised;
  }
  if (status == "unresolved") {
    return KeyStatus::kUnresolved;
  }
  return std::nullopt;
}

std::optional<base::Time> ParseTimestamp(const base::DictValue& dict,
                                         std::string_view key) {
  const std::string* raw = dict.FindString(key);
  if (!raw) {
    return std::nullopt;
  }
  base::Time parsed;
  if (!base::Time::FromUTCString(raw->c_str(), &parsed)) {
    return std::nullopt;
  }
  return parsed;
}

std::optional<AppSettings> ParseApp(const base::DictValue& dict) {
  const std::string* origin = dict.FindString("origin");
  const std::string* write = dict.FindString("write");
  if (!origin || !write) {
    return std::nullopt;
  }
  AppSettings app;
  app.origin = *origin;
  if (*write == "allowed") {
    app.write = WritePermission::kAllowed;
  } else if (*write == "blocked") {
    app.write = WritePermission::kBlocked;
  } else if (*write == "undecided") {
    app.write = WritePermission::kUndecided;
  } else {
    return std::nullopt;
  }
  if (const std::string* content = dict.FindString("content")) {
    app.content = *content;
  }
  // A double, as it may not fit in an int.
  if (std::optional<double> seconds = dict.FindDouble("expires_in")) {
    app.expires_in = base::Seconds(*seconds);
  }
  return app;
}

std::optional<Contact> ParseContact(const base::DictValue& dict) {
  const std::string* identity = dict.FindString("identity");
  const std::string* state_str = dict.FindString("state");
  const std::string* public_key = dict.FindString("public_key");
  const std::string* head = dict.FindString("head");
  const std::string* key_status_str = dict.FindString("key_status");
  if (!identity || !state_str || !public_key || !head || !key_status_str) {
    return std::nullopt;
  }
  std::optional<ContactState> state = ParseContactState(*state_str);
  std::optional<KeyStatus> key_status = ParseKeyStatus(*key_status_str);
  std::optional<base::Time> created = ParseTimestamp(dict, "created");
  std::optional<base::Time> updated = ParseTimestamp(dict, "updated");
  std::optional<base::Time> resolved = ParseTimestamp(dict, "resolved");
  if (!state || !key_status || !created || !updated || !resolved) {
    return std::nullopt;
  }

  Contact contact;
  contact.identity = *identity;
  if (const std::string* nickname = dict.FindString("nickname")) {
    contact.nickname = *nickname;
  }
  contact.state = *state;
  if (const std::string* notes = dict.FindString("notes")) {
    contact.notes = *notes;
  }
  contact.created = *created;
  contact.updated = *updated;
  contact.public_key = *public_key;
  contact.head = *head;
  contact.key_status = *key_status;
  contact.resolved = *resolved;

  if (const base::Value* claims_val = dict.Find("claims")) {
    if (!claims_val->is_dict()) {
      return std::nullopt;
    }
    for (const auto [key, value] : claims_val->GetDict()) {
      if (value.is_string()) {
        contact.claims.emplace(key, value.GetString());
      } else if (std::optional<std::string> json = base::WriteJson(value)) {
        contact.claims.emplace(key, std::move(*json));
      }
    }
  }
  return contact;
}

std::optional<ContactList> ParseContactList(const base::DictValue& dict) {
  std::optional<double> revision = dict.FindDouble("revision");
  const base::ListValue* list = dict.FindList("contacts");
  // Reject non-integers and values beyond IEEE-754 exact integer precision.
  constexpr double kMaxExactRevision = 9007199254740991.0;
  if (!revision || !list || !std::isfinite(*revision) || *revision < 0 ||
      std::floor(*revision) != *revision || *revision > kMaxExactRevision) {
    return std::nullopt;
  }
  ContactList result;
  result.revision = static_cast<uint64_t>(*revision);
  result.contacts.reserve(list->size());
  for (const base::Value& entry : *list) {
    std::optional<Contact> contact =
        entry.is_dict() ? ParseContact(entry.GetDict()) : std::nullopt;
    if (!contact) {
      return std::nullopt;
    }
    result.contacts.push_back(std::move(*contact));
  }
  return result;
}

base::unexpected<AdminError> InvalidResponse() {
  return base::unexpected(AdminError(AdminError::Kind::kRejected, ""));
}

void ReturnApp(AnttpAdmin::AppCallback callback,
               base::expected<base::DictValue, AdminError> response) {
  if (!response.has_value()) {
    std::move(callback).Run(base::unexpected(std::move(response.error())));
    return;
  }
  std::optional<AppSettings> app = ParseApp(*response);
  if (!app) {
    std::move(callback).Run(InvalidResponse());
    return;
  }
  std::move(callback).Run(std::move(*app));
}

void ReturnApps(AnttpAdmin::AppsCallback callback,
                base::expected<base::DictValue, AdminError> response) {
  if (!response.has_value()) {
    std::move(callback).Run(base::unexpected(std::move(response.error())));
    return;
  }
  const base::ListValue* list = response->FindList("apps");
  if (!list) {
    std::move(callback).Run(InvalidResponse());
    return;
  }
  std::vector<AppSettings> apps;
  for (const base::Value& entry : *list) {
    std::optional<AppSettings> app =
        entry.is_dict() ? ParseApp(entry.GetDict()) : std::nullopt;
    if (!app) {
      std::move(callback).Run(InvalidResponse());
      return;
    }
    apps.push_back(std::move(*app));
  }
  std::move(callback).Run(std::move(apps));
}

void ReturnContact(AnttpAdmin::ContactCallback callback,
                   base::expected<base::DictValue, AdminError> response) {
  if (!response.has_value()) {
    std::move(callback).Run(base::unexpected(std::move(response.error())));
    return;
  }
  std::optional<Contact> contact = ParseContact(*response);
  if (!contact) {
    std::move(callback).Run(InvalidResponse());
    return;
  }
  std::move(callback).Run(std::move(*contact));
}

void ReturnContacts(AnttpAdmin::ContactsCallback callback,
                    base::expected<base::DictValue, AdminError> response) {
  if (!response.has_value()) {
    std::move(callback).Run(base::unexpected(std::move(response.error())));
    return;
  }
  std::optional<ContactList> list = ParseContactList(*response);
  if (!list) {
    std::move(callback).Run(InvalidResponse());
    return;
  }
  std::move(callback).Run(std::move(*list));
}

void ReturnRefreshedContacts(
    AnttpAdmin::RefreshedContactsCallback callback,
    base::expected<base::DictValue, AdminError> response) {
  if (!response.has_value()) {
    std::move(callback).Run(base::unexpected(std::move(response.error())));
    return;
  }
  std::optional<ContactList> list = ParseContactList(*response);
  const base::ListValue* failed_list = response->FindList("failed");
  if (!list || !failed_list) {
    std::move(callback).Run(InvalidResponse());
    return;
  }
  RefreshedContacts result;
  result.list = std::move(*list);
  for (const base::Value& entry : *failed_list) {
    if (!entry.is_dict()) {
      std::move(callback).Run(InvalidResponse());
      return;
    }
    const std::string* identity = entry.GetDict().FindString("identity");
    const std::string* error = entry.GetDict().FindString("error");
    if (!identity || !error) {
      std::move(callback).Run(InvalidResponse());
      return;
    }
    result.failed.push_back(FailedRefresh{*identity, *error});
  }
  std::move(callback).Run(std::move(result));
}

}  // namespace

AnttpAdminClient::PendingRequest::PendingRequest() = default;
AnttpAdminClient::PendingRequest::~PendingRequest() = default;

// static
AnttpAdminClient::Config AnttpAdminClient::Config::FromCommandLine(
    const base::CommandLine& command_line) {
  Config config;
  int port = 0;
  config.port = base::StringToInt(
                    command_line.GetSwitchValueASCII(kAnttpAdminPortSwitch),
                    &port) &&
                        port > 0 && port <= 65535
                    ? port
                    : kDefaultAdminPort;
  config.token_file =
      command_line.GetSwitchValuePath(kAnttpAdminTokenFileSwitch);
  if (config.token_file.empty()) {
    config.token_file = DefaultTokenFile();
  }
  return config;
}

AnttpAdminClient::AnttpAdminClient(Config config, FactoryGetter get_factory)
    : config_(std::move(config)), get_factory_(std::move(get_factory)) {}

AnttpAdminClient::~AnttpAdminClient() = default;

void AnttpAdminClient::ListApps(AppsCallback callback) {
  Send(net::HttpRequestHeaders::kGetMethod, "/apps", std::nullopt, std::nullopt,
       kTimeout, base::BindOnce(&ReturnApps, std::move(callback)));
}

void AnttpAdminClient::GetApp(const std::string& origin, AppCallback callback) {
  Send(net::HttpRequestHeaders::kGetMethod, "/apps",
       QueryParam{"origin", origin}, std::nullopt, kTimeout,
       base::BindOnce(&ReturnApp, std::move(callback)));
}

void AnttpAdminClient::AllowApp(const std::string& origin,
                                std::optional<base::TimeDelta> expires_in,
                                AppCallback callback) {
  base::DictValue body;
  body.Set("origin", origin);
  body.Set("write", "allowed");
  if (expires_in) {
    body.Set("expires_in", static_cast<int>(expires_in->InSeconds()));
  }
  Send(net::HttpRequestHeaders::kPutMethod, "/apps", std::nullopt,
       std::move(body), kTimeout,
       base::BindOnce(&ReturnApp, std::move(callback)));
}

void AnttpAdminClient::BlockApp(const std::string& origin,
                                AppCallback callback) {
  base::DictValue body;
  body.Set("origin", origin);
  body.Set("write", "blocked");
  Send(net::HttpRequestHeaders::kPutMethod, "/apps", std::nullopt,
       std::move(body), kTimeout,
       base::BindOnce(&ReturnApp, std::move(callback)));
}

void AnttpAdminClient::RemoveApp(const std::string& origin,
                                 AppCallback callback) {
  Send(net::HttpRequestHeaders::kDeleteMethod, "/apps",
       QueryParam{"origin", origin}, std::nullopt, kTimeout,
       base::BindOnce(&ReturnApp, std::move(callback)));
}

void AnttpAdminClient::ListContacts(ContactsCallback callback) {
  Send(net::HttpRequestHeaders::kGetMethod, "/contacts", std::nullopt,
       std::nullopt, kTimeout,
       base::BindOnce(&ReturnContacts, std::move(callback)));
}

base::ScopedClosureRunner AnttpAdminClient::WatchContacts(
    uint64_t after_revision,
    ContactsCallback callback) {
  const uint64_t request_id =
      Send(net::HttpRequestHeaders::kGetMethod, "/contacts",
           QueryParam{"after", base::NumberToString(after_revision)},
           std::nullopt, kWatchTimeout,
           base::BindOnce(&ReturnContacts, std::move(callback)));
  return base::ScopedClosureRunner(base::BindOnce(
      &AnttpAdminClient::CancelRequest, weak_factory_.GetWeakPtr(),
      request_id));
}

void AnttpAdminClient::GetContact(const std::string& identity,
                                  ContactCallback callback) {
  Send(net::HttpRequestHeaders::kGetMethod, "/contacts",
       QueryParam{"identity", identity}, std::nullopt, kTimeout,
       base::BindOnce(&ReturnContact, std::move(callback)));
}

void AnttpAdminClient::AddContact(NewContact contact,
                                  ContactCallback callback) {
  base::DictValue body;
  body.Set("address", std::move(contact.address));
  if (contact.nickname) {
    body.Set("nickname", std::move(*contact.nickname));
  }
  body.Set("state", ContactStateToString(contact.state));
  if (contact.notes) {
    body.Set("notes", std::move(*contact.notes));
  }
  Send(net::HttpRequestHeaders::kPostMethod, "/contacts", std::nullopt,
       std::move(body), kTimeout,
       base::BindOnce(&ReturnContact, std::move(callback)));
}

void AnttpAdminClient::UpdateContact(ContactUpdate update,
                                     ContactCallback callback) {
  base::DictValue body;
  body.Set("identity", std::move(update.identity));
  if (update.nickname) {
    body.Set("nickname", std::move(*update.nickname));
  }
  if (update.state) {
    body.Set("state", ContactStateToString(*update.state));
  }
  if (update.notes) {
    body.Set("notes", std::move(*update.notes));
  }
  Send(net::HttpRequestHeaders::kPutMethod, "/contacts", std::nullopt,
       std::move(body), kTimeout,
       base::BindOnce(&ReturnContact, std::move(callback)));
}

void AnttpAdminClient::RemoveContact(const std::string& identity,
                                     ContactCallback callback) {
  Send(net::HttpRequestHeaders::kDeleteMethod, "/contacts",
       QueryParam{"identity", identity}, std::nullopt, kTimeout,
       base::BindOnce(&ReturnContact, std::move(callback)));
}

void AnttpAdminClient::RefreshContact(const std::string& identity,
                                      ContactCallback callback) {
  Send(net::HttpRequestHeaders::kPostMethod, "/contacts/refresh",
       QueryParam{"identity", identity}, std::nullopt, kTimeout,
       base::BindOnce(&ReturnContact, std::move(callback)));
}

void AnttpAdminClient::RefreshAllContacts(RefreshedContactsCallback callback) {
  Send(net::HttpRequestHeaders::kPostMethod, "/contacts/refresh", std::nullopt,
       std::nullopt, kRefreshAllTimeout,
       base::BindOnce(&ReturnRefreshedContacts, std::move(callback)));
}

uint64_t AnttpAdminClient::Send(const char* method,
                                std::string path,
                                std::optional<QueryParam> query,
                                std::optional<base::DictValue> body,
                                base::TimeDelta timeout,
                                ResponseCallback callback) {
  const uint64_t request_id = next_request_id_++;
  requests_.try_emplace(request_id);
  // Read each time, as AntTP writes a new token whenever it starts.
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&ReadToken, config_.token_file),
      base::BindOnce(&AnttpAdminClient::SendWithToken,
                     weak_factory_.GetWeakPtr(), request_id, method,
                     std::move(path), std::move(query), std::move(body),
                     timeout, std::move(callback)));
  return request_id;
}

void AnttpAdminClient::SendWithToken(uint64_t request_id,
                                     const char* method,
                                     std::string path,
                                     std::optional<QueryParam> query,
                                     std::optional<base::DictValue> body,
                                     base::TimeDelta timeout,
                                     ResponseCallback callback,
                                     std::string token) {
  auto it = requests_.find(request_id);
  if (it == requests_.end()) {
    return;  // Cancelled while reading the token.
  }
  if (token.empty()) {
    requests_.erase(it);
    std::move(callback).Run(
        base::unexpected(AdminError(AdminError::Kind::kUnavailable, "")));
    return;
  }

  auto request = std::make_unique<network::ResourceRequest>();
  // Not localhost, which can also lead to [::1]. AntTP doesn't listen there,
  // so another program could, and would be sent the token.
  request->url = GURL(base::StrCat(
      {"http://127.0.0.1:", base::NumberToString(config_.port), path}));
  if (query) {
    request->url =
        net::AppendQueryParameter(request->url, query->first, query->second);
  }
  request->method = method;
  request->load_flags = net::LOAD_DISABLE_CACHE;
  request->credentials_mode = network::mojom::CredentialsMode::kOmit;
  // Never take the token anywhere else.
  request->redirect_mode = network::mojom::RedirectMode::kError;
  request->headers.SetHeader(net::HttpRequestHeaders::kAuthorization,
                             base::StrCat({"Bearer ", token}));

  std::unique_ptr<network::SimpleURLLoader> owned_loader =
      network::SimpleURLLoader::Create(std::move(request), kTrafficAnnotation);
  network::SimpleURLLoader* loader = owned_loader.get();
  loader->SetAllowHttpErrorResults(true);  // They say what went wrong.
  loader->SetTimeoutDuration(timeout);
  if (body) {
    loader->AttachStringForUpload(base::WriteJson(*body).value_or(""),
                                  "application/json");
  }
  it->second.loader = std::move(owned_loader);
  // Unretained is safe, as `this` owns the loader in `requests_`.
  loader->DownloadToString(
      get_factory_.Run().get(),
      base::BindOnce(&AnttpAdminClient::OnResponse, base::Unretained(this),
                     request_id, std::move(callback)),
      kMaxResponseSize);
}

void AnttpAdminClient::OnResponse(uint64_t request_id,
                                  ResponseCallback callback,
                                  std::optional<std::string> response) {
  auto it = requests_.find(request_id);
  if (it == requests_.end()) {
    return;
  }
  network::SimpleURLLoader* loader = it->second.loader.get();
  int status = 0;
  if (loader && loader->ResponseInfo() && loader->ResponseInfo()->headers) {
    status = loader->ResponseInfo()->headers->response_code();
  }
  requests_.erase(it);

  // The callback may delete `this`, so it is run last.
  if (!response || status == 0) {
    std::move(callback).Run(
        base::unexpected(AdminError(AdminError::Kind::kUnavailable, "")));
    return;
  }
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(*response, base::JSON_PARSE_RFC);
  if (status != net::HTTP_OK && status != net::HTTP_CREATED) {
    const std::string* message = dict ? dict->FindString("error") : nullptr;
    std::optional<std::string> conflict_identity;
    if (status == net::HTTP_CONFLICT && dict) {
      if (const std::string* existing = dict->FindString("identity")) {
        conflict_identity = *existing;
      }
    }
    const bool is_unauthorized =
        status == net::HTTP_UNAUTHORIZED || status == net::HTTP_FORBIDDEN;
    std::move(callback).Run(base::unexpected(AdminError(
        is_unauthorized ? AdminError::Kind::kUnauthorized
                        : AdminError::Kind::kRejected,
        message ? *message : std::string(), std::move(conflict_identity))));
    return;
  }
  if (!dict) {
    std::move(callback).Run(InvalidResponse());
    return;
  }
  std::move(callback).Run(std::move(*dict));
}

void AnttpAdminClient::CancelRequest(uint64_t request_id) {
  requests_.erase(request_id);
}

}  // namespace anttp
