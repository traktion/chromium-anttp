// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/anttp_write_prompter.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "components/anttp/browser/anttp_admin_service.h"
#include "components/anttp/common/anttp_constants.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "ui/base/page_transition_types.h"
#include "url/url_constants.h"

namespace anttp {

namespace {

// AntTP gives origins as anttp://, while a page's own can also be http://.
std::string_view WithoutScheme(std::string_view origin) {
  const size_t separator = origin.find("://");
  return separator == std::string_view::npos ? origin
                                             : origin.substr(separator + 3);
}

class TabObserver : public content::WebContentsObserver,
                    public content::WebContentsUserData<TabObserver> {
 public:
  ~TabObserver() override = default;

  // content::WebContentsObserver:
  void DidFinishNavigation(content::NavigationHandle* handle) override {
    if (!handle->IsInPrimaryMainFrame() || !handle->HasCommitted() ||
        handle->IsSameDocument()) {
      return;
    }
    // A page must not be able to bring its own prompt back. Going back or
    // forward doesn't count, as a page can do that too, and it isn't always
    // reported as started by the page.
    is_opened_by_user_ =
        !handle->IsRendererInitiated() &&
        !(handle->GetPageTransition() & ui::PAGE_TRANSITION_FORWARD_BACK);
    AnttpAdminService::GetOrCreate(web_contents()->GetBrowserContext())
        .prompter()
        .OnPageChanged(web_contents(),
                       handle->GetRenderFrameHost()->GetLastCommittedOrigin(),
                       is_opened_by_user_);
  }

  // Whether the user opened the page that the tab shows now.
  bool is_opened_by_user() const { return is_opened_by_user_; }

 private:
  friend class content::WebContentsUserData<TabObserver>;
  explicit TabObserver(content::WebContents* web_contents)
      : content::WebContentsObserver(web_contents),
        content::WebContentsUserData<TabObserver>(*web_contents) {}

  bool is_opened_by_user_ = false;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(TabObserver);

}  // namespace

AnttpWritePrompter::AnttpWritePrompter(AnttpAdmin& admin) : admin_(admin) {}

AnttpWritePrompter::~AnttpWritePrompter() = default;

// static
void AnttpWritePrompter::ObserveTab(content::WebContents* web_contents) {
  TabObserver::CreateForWebContents(web_contents);
}

void AnttpWritePrompter::OnApiRefused(
    const url::Origin& app,
    content::GlobalRenderFrameHostId frame_id) {
  // AntTP can only allow these. This leaves out opaque origins too.
  if (app.scheme() != kAnttpScheme && app.scheme() != url::kHttpScheme) {
    return;
  }
  content::RenderFrameHost* frame = content::RenderFrameHost::FromID(frame_id);
  if (!CanShowWritePrompt() || !frame || !frame->IsActive()) {
    return;
  }
  content::WebContents* tab = content::WebContents::FromRenderFrameHost(frame);

  // For pages that ObserveTab() wasn't called for, i.e. http://localhost.
  ObserveTab(tab);

  // One prompt at a time for an app and for a tab, or a page could show many
  // by embedding other apps.
  auto matches = [&](const Entry& entry) {
    return entry.app == app || entry.tab.get() == tab;
  };
  if (std::ranges::any_of(active_, matches) ||
      std::ranges::any_of(dismissed_, matches)) {
    return;
  }
  active_.push_back({app, tab->GetWeakPtr(),
                     tab->GetPrimaryMainFrame()->GetLastCommittedOrigin()});
  admin_->GetApp(app.Serialize(),
                 base::BindOnce(&AnttpWritePrompter::OnLookup,
                                weak_factory_.GetWeakPtr(), app, frame_id));
}

void AnttpWritePrompter::OnPageChanged(content::WebContents* web_contents,
                                       const url::Origin& page,
                                       bool is_opened_by_user) {
  if (is_opened_by_user) {
    std::erase_if(dismissed_, [&](const Entry& entry) {
      return entry.app == page || entry.tab.get() == web_contents;
    });
  }
  // Other apps may ask in the tab once it shows another page.
  for (std::vector<Entry>* entries : {&active_, &dismissed_}) {
    for (Entry& entry : *entries) {
      if (entry.tab.get() == web_contents && entry.page != page) {
        entry.tab = nullptr;
      }
    }
  }
}

void AnttpWritePrompter::ForgetDismissal(std::string_view origin) {
  std::erase_if(dismissed_, [&](const Entry& entry) {
    return WithoutScheme(entry.app.Serialize()) == WithoutScheme(origin);
  });
}

void AnttpWritePrompter::OnLookup(
    const url::Origin& app,
    content::GlobalRenderFrameHostId frame_id,
    base::expected<AppSettings, AdminError> settings) {
  // The page may have gone meanwhile.
  content::RenderFrameHost* frame = content::RenderFrameHost::FromID(frame_id);
  if (!settings.has_value() || settings->write != WritePermission::kUndecided ||
      !frame || !frame->IsActive()) {
    Finish(app);
    return;
  }
  content::WebContents* tab = content::WebContents::FromRenderFrameHost(frame);
  ShowWritePrompt(
      tab, app, IsSharedOrigin(app.Serialize()),
      base::BindOnce(&AnttpWritePrompter::OnChoice, weak_factory_.GetWeakPtr(),
                     app, tab->GetWeakPtr(),
                     tab->GetPrimaryMainFrame()->GetWeakDocumentPtr()));
}

void AnttpWritePrompter::OnChoice(const url::Origin& app,
                                  base::WeakPtr<content::WebContents> tab,
                                  content::WeakDocumentPtr page,
                                  WriteChoice choice) {
  if (choice == WriteChoice::kDismissed || choice == WriteChoice::kClosed) {
    Finish(app);
    if (!tab || tab->IsBeingDestroyed()) {
      return;  // Closing a tab says nothing about the app in other ones.
    }
    content::RenderFrameHost* page_frame = page.AsRenderFrameHostIfValid();
    if (choice == WriteChoice::kDismissed ||
        (page_frame && page_frame->IsInPrimaryMainFrame())) {
      dismissed_.push_back(
          {app, tab, tab->GetPrimaryMainFrame()->GetLastCommittedOrigin()});
      return;
    }
    // The tab has moved on. If that was the page's doing, it may have been to
    // get rid of the prompt, so don't let the app ask again.
    TabObserver* observer = TabObserver::FromWebContents(tab.get());
    if (!observer || !observer->is_opened_by_user()) {
      dismissed_.push_back({app, nullptr, app});
    }
    return;
  }
  auto on_saved = base::BindOnce(&AnttpWritePrompter::OnSaved,
                                 weak_factory_.GetWeakPtr(), app, tab);
  if (choice == WriteChoice::kBlock) {
    admin_->BlockApp(app.Serialize(), std::move(on_saved));
    return;
  }
  admin_->AllowApp(app.Serialize(),
                   choice == WriteChoice::kAllowForLimitedTime
                       ? std::make_optional(kLimitedPermission)
                       : std::nullopt,
                   std::move(on_saved));
}

void AnttpWritePrompter::OnSaved(
    const url::Origin& app,
    base::WeakPtr<content::WebContents> tab,
    base::expected<AppSettings, AdminError> settings) {
  Finish(app);
  if (!settings.has_value() && tab) {
    ShowWriteError(tab.get(), app, GetWriteErrorText(settings.error()));
  }
}

void AnttpWritePrompter::Finish(const url::Origin& app) {
  std::erase_if(active_, [&](const Entry& entry) { return entry.app == app; });
}

std::u16string GetWriteErrorText(const AdminError& error) {
  switch (error.kind) {
    case AdminError::Kind::kUnavailable:
      return u"AntTP didn't answer. Check that it is running, then try again "
             u"in the app.";
    case AdminError::Kind::kUnauthorized:
      return u"AntTP didn't accept the browser's admin token. Check that they "
             u"use the same token file, then try again in the app.";
    case AdminError::Kind::kRejected:
      return error.message.empty()
                 ? u"AntTP couldn't save it."
                 : base::StrCat(
                       {u"AntTP's reason: ", base::UTF8ToUTF16(error.message)});
  }
}

}  // namespace anttp
