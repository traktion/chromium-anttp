// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ANTTP_BROWSER_ANTTP_ADMIN_H_
#define COMPONENTS_ANTTP_BROWSER_ANTTP_ADMIN_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/callback.h"
#include "base/time/time.h"
#include "base/types/expected.h"

namespace anttp {

// How long an app is allowed for, unless it is allowed for good.
inline constexpr base::TimeDelta kLimitedPermission = base::Minutes(15);

// Whether AntTP serves many apps from this origin, by path: localhost and IP
// addresses. Must match App::is_shared() in AntTP, which refuses to allow
// these for good.
bool IsSharedOrigin(std::string_view origin);

enum class WritePermission { kUndecided, kAllowed, kBlocked };

// An app, and what the user decided about it.
struct AppSettings {
  AppSettings();
  AppSettings(const AppSettings&);
  AppSettings& operator=(const AppSettings&);
  ~AppSettings();

  // anttp://<host>, or "none" for clients that send no Origin, e.g. curl.
  std::string origin;
  WritePermission write = WritePermission::kUndecided;
  // The address the app's name led to when it was allowed.
  std::optional<std::string> content;
  // Set if the app is only allowed for a limited time.
  std::optional<base::TimeDelta> expires_in;
};

struct AdminError {
  enum class Kind {
    // AntTP isn't running, or runs without --app-permissions.
    kUnavailable,
    // The token is missing or wrong.
    kUnauthorized,
    // AntTP answered, but didn't do it, e.g. as the app's name leads nowhere.
    kRejected,
  };
  Kind kind;
  // AntTP's reason, if it gave one. Untrusted text.
  std::string message;
};

// AntTP's private admin API, which chooses which apps may write. Only for use
// in the browser process: a page or an app must never reach it. An embedded
// AntTP can implement this with direct calls.
class AnttpAdmin {
 public:
  using AppCallback =
      base::OnceCallback<void(base::expected<AppSettings, AdminError>)>;
  using AppsCallback = base::OnceCallback<void(
      base::expected<std::vector<AppSettings>, AdminError>)>;

  virtual ~AnttpAdmin() = default;

  // Every app that is allowed or blocked.
  virtual void ListApps(AppsCallback callback) = 0;
  // One app, which is undecided if AntTP doesn't know it.
  virtual void GetApp(const std::string& origin, AppCallback callback) = 0;
  // `expires_in` is required to allow an app on localhost or an IP address.
  virtual void AllowApp(const std::string& origin,
                        std::optional<base::TimeDelta> expires_in,
                        AppCallback callback) = 0;
  virtual void BlockApp(const std::string& origin, AppCallback callback) = 0;
  // Makes the app undecided again.
  virtual void RemoveApp(const std::string& origin, AppCallback callback) = 0;
};

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_BROWSER_ANTTP_ADMIN_H_
