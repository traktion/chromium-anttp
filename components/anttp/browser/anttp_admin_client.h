// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ANTTP_BROWSER_ANTTP_ADMIN_CLIENT_H_
#define COMPONENTS_ANTTP_BROWSER_ANTTP_ADMIN_CLIENT_H_

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/anttp/browser/anttp_admin.h"

namespace base {
class CommandLine;
}  // namespace base

namespace network {
class SharedURLLoaderFactory;
class SimpleURLLoader;
}  // namespace network

namespace anttp {

// Calls the admin API of an AntTP that runs as its own process, over HTTP.
class AnttpAdminClient : public AnttpAdmin {
 public:
  using FactoryGetter =
      base::RepeatingCallback<scoped_refptr<network::SharedURLLoaderFactory>()>;

  struct Config {
    // From the command line, or else AntTP's own defaults.
    static Config FromCommandLine(const base::CommandLine& command_line);

    int port = 0;
    base::FilePath token_file;
  };

  // `get_factory` must connect directly: the admin API can't be reached
  // through the proxy that a profile's own factories use.
  AnttpAdminClient(Config config, FactoryGetter get_factory);
  AnttpAdminClient(const AnttpAdminClient&) = delete;
  AnttpAdminClient& operator=(const AnttpAdminClient&) = delete;
  ~AnttpAdminClient() override;

  // AnttpAdmin:
  void ListApps(AppsCallback callback) override;
  void GetApp(const std::string& origin, AppCallback callback) override;
  void AllowApp(const std::string& origin,
                std::optional<base::TimeDelta> expires_in,
                AppCallback callback) override;
  void BlockApp(const std::string& origin, AppCallback callback) override;
  void RemoveApp(const std::string& origin, AppCallback callback) override;

  void ListContacts(ContactsCallback callback) override;
  base::ScopedClosureRunner WatchContacts(uint64_t after_revision,
                                          ContactsCallback callback) override;
  void GetContact(const std::string& identity,
                  ContactCallback callback) override;
  void AddContact(NewContact contact, ContactCallback callback) override;
  void UpdateContact(ContactUpdate update, ContactCallback callback) override;
  void RemoveContact(const std::string& identity,
                     ContactCallback callback) override;
  void RefreshContact(const std::string& identity,
                      ContactCallback callback) override;
  void RefreshAllContacts(RefreshedContactsCallback callback) override;

 private:
  using ResponseCallback =
      base::OnceCallback<void(base::expected<base::DictValue, AdminError>)>;
  using QueryParam = std::pair<std::string, std::string>;

  struct PendingRequest {
    PendingRequest();
    ~PendingRequest();

    std::unique_ptr<network::SimpleURLLoader> loader;
  };

  // Sends an admin HTTP request and returns its request ID (which can be passed
  // to CancelRequest()).
  uint64_t Send(const char* method,
                std::string path,
                std::optional<QueryParam> query,
                std::optional<base::DictValue> body,
                base::TimeDelta timeout,
                ResponseCallback callback);
  void SendWithToken(uint64_t request_id,
                     const char* method,
                     std::string path,
                     std::optional<QueryParam> query,
                     std::optional<base::DictValue> body,
                     base::TimeDelta timeout,
                     ResponseCallback callback,
                     std::string token);
  void OnResponse(uint64_t request_id,
                  ResponseCallback callback,
                  std::optional<std::string> response);
  void CancelRequest(uint64_t request_id);

  const Config config_;
  const FactoryGetter get_factory_;
  uint64_t next_request_id_ = 1;
  std::map<uint64_t, PendingRequest> requests_;
  base::WeakPtrFactory<AnttpAdminClient> weak_factory_{this};
};

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_BROWSER_ANTTP_ADMIN_CLIENT_H_
