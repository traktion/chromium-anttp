// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/anttp_admin_client.h"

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
constexpr size_t kMaxResponseSize = 1024 * 1024;
// Allowing an app looks its name up on the network, which can be slow.
constexpr base::TimeDelta kTimeout = base::Seconds(30);

constexpr net::NetworkTrafficAnnotationTag kTrafficAnnotation =
    net::DefineNetworkTrafficAnnotation("anttp_admin", R"(
        semantics {
          sender: "AntTP app permissions"
          description:
            "Asks the AntTP proxy on this computer which apps may write to "
            "the network, and tells it what the user has decided."
          trigger:
            "An app is refused by AntTP's REST API, or the user changes what "
            "an app may do."
          data: "The app's origin, the user's choice and AntTP's token."
          destination: LOCAL
        }
        policy {
          cookies_allowed: NO
          setting: "Not sent if AntTP runs without --app-permissions."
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

base::unexpected<AdminError> InvalidResponse() {
  return base::unexpected(AdminError{AdminError::Kind::kRejected, ""});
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

}  // namespace

AppSettings::AppSettings() = default;
AppSettings::AppSettings(const AppSettings&) = default;
AppSettings& AppSettings::operator=(const AppSettings&) = default;
AppSettings::~AppSettings() = default;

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
  Send(net::HttpRequestHeaders::kGetMethod, std::nullopt, std::nullopt,
       base::BindOnce(&ReturnApps, std::move(callback)));
}

void AnttpAdminClient::GetApp(const std::string& origin, AppCallback callback) {
  Send(net::HttpRequestHeaders::kGetMethod, origin, std::nullopt,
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
  Send(net::HttpRequestHeaders::kPutMethod, std::nullopt, std::move(body),
       base::BindOnce(&ReturnApp, std::move(callback)));
}

void AnttpAdminClient::BlockApp(const std::string& origin,
                                AppCallback callback) {
  base::DictValue body;
  body.Set("origin", origin);
  body.Set("write", "blocked");
  Send(net::HttpRequestHeaders::kPutMethod, std::nullopt, std::move(body),
       base::BindOnce(&ReturnApp, std::move(callback)));
}

void AnttpAdminClient::RemoveApp(const std::string& origin,
                                 AppCallback callback) {
  Send(net::HttpRequestHeaders::kDeleteMethod, origin, std::nullopt,
       base::BindOnce(&ReturnApp, std::move(callback)));
}

void AnttpAdminClient::Send(const char* method,
                            std::optional<std::string> origin,
                            std::optional<base::DictValue> body,
                            ResponseCallback callback) {
  // Read each time, as AntTP writes a new token whenever it starts.
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&ReadToken, config_.token_file),
      base::BindOnce(&AnttpAdminClient::SendWithToken,
                     weak_factory_.GetWeakPtr(), method, std::move(origin),
                     std::move(body), std::move(callback)));
}

void AnttpAdminClient::SendWithToken(const char* method,
                                     std::optional<std::string> origin,
                                     std::optional<base::DictValue> body,
                                     ResponseCallback callback,
                                     std::string token) {
  if (token.empty()) {
    std::move(callback).Run(
        base::unexpected(AdminError{AdminError::Kind::kUnavailable, ""}));
    return;
  }

  auto request = std::make_unique<network::ResourceRequest>();
  // Not localhost, which can also lead to [::1]. AntTP doesn't listen there,
  // so another program could, and would be sent the token.
  request->url = GURL(base::StrCat(
      {"http://127.0.0.1:", base::NumberToString(config_.port), "/apps"}));
  if (origin) {
    request->url = net::AppendQueryParameter(request->url, "origin", *origin);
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
  loader->SetTimeoutDuration(kTimeout);
  if (body) {
    loader->AttachStringForUpload(base::WriteJson(*body).value_or(""),
                                  "application/json");
  }
  loaders_.insert(std::move(owned_loader));
  // Unretained is safe, as `this` owns the loader.
  loader->DownloadToString(
      get_factory_.Run().get(),
      base::BindOnce(&AnttpAdminClient::OnResponse, base::Unretained(this),
                     loader, std::move(callback)),
      kMaxResponseSize);
}

void AnttpAdminClient::OnResponse(network::SimpleURLLoader* loader,
                                  ResponseCallback callback,
                                  std::optional<std::string> response) {
  int status = 0;
  if (loader->ResponseInfo() && loader->ResponseInfo()->headers) {
    status = loader->ResponseInfo()->headers->response_code();
  }
  loaders_.erase(loaders_.find(loader));

  // The callback may delete `this`, so it is run last.
  if (!response || status == 0) {
    std::move(callback).Run(
        base::unexpected(AdminError{AdminError::Kind::kUnavailable, ""}));
    return;
  }
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(*response, base::JSON_PARSE_RFC);
  if (status != net::HTTP_OK) {
    const std::string* message = dict ? dict->FindString("error") : nullptr;
    const bool is_unauthorized =
        status == net::HTTP_UNAUTHORIZED || status == net::HTTP_FORBIDDEN;
    std::move(callback).Run(base::unexpected(
        AdminError{is_unauthorized ? AdminError::Kind::kUnauthorized
                                   : AdminError::Kind::kRejected,
                   message ? *message : std::string()}));
    return;
  }
  if (!dict) {
    std::move(callback).Run(InvalidResponse());
    return;
  }
  std::move(callback).Run(std::move(*dict));
}

}  // namespace anttp
