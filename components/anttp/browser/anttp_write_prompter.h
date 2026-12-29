// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ANTTP_BROWSER_ANTTP_WRITE_PROMPTER_H_
#define COMPONENTS_ANTTP_BROWSER_ANTTP_WRITE_PROMPTER_H_

#include <memory>
#include <string>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "base/supports_user_data.h"
#include "base/types/expected.h"
#include "components/anttp/browser/anttp_admin.h"
#include "components/anttp/browser/anttp_write_prompt.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/weak_document_ptr.h"
#include "url/origin.h"

namespace content {
class BrowserContext;
class WebContents;
}  // namespace content

namespace anttp {

// Decides whether to ask the user about an app that AntTP has refused, and
// tells AntTP the answer. There is one for each profile.
class AnttpWritePrompter : public base::SupportsUserData::Data {
 public:
  static AnttpWritePrompter* GetOrCreate(content::BrowserContext* context);

  explicit AnttpWritePrompter(std::unique_ptr<AnttpAdmin> admin);
  AnttpWritePrompter(const AnttpWritePrompter&) = delete;
  AnttpWritePrompter& operator=(const AnttpWritePrompter&) = delete;
  ~AnttpWritePrompter() override;

  // Notes when the user opens or reloads a page in this tab, after which its
  // app may ask again. Call when a tab starts to load an anttp:// page.
  static void ObserveTab(content::WebContents* web_contents);

  // `app` must be an origin that the browser has checked.
  void OnApiRefused(const url::Origin& app,
                    content::GlobalRenderFrameHostId frame_id);

  // Another page has loaded in the tab.
  void OnPageChanged(content::WebContents* web_contents,
                     const url::Origin& page,
                     bool is_opened_by_user);

 private:
  // An app that is being asked about, or whose prompt was dismissed. No other
  // app may ask in `tab` either while it shows `page`, which embeds the app or
  // is the app itself.
  struct Entry {
    url::Origin app;
    base::WeakPtr<content::WebContents> tab;
    url::Origin page;
  };

  void OnLookup(const url::Origin& app,
                content::GlobalRenderFrameHostId frame_id,
                base::expected<AppSettings, AdminError> settings);
  void OnChoice(const url::Origin& app,
                base::WeakPtr<content::WebContents> tab,
                content::WeakDocumentPtr page,
                WriteChoice choice);
  void OnSaved(const url::Origin& app,
               base::WeakPtr<content::WebContents> tab,
               base::expected<AppSettings, AdminError> settings);
  void Finish(const url::Origin& app);

  const std::unique_ptr<AnttpAdmin> admin_;
  std::vector<Entry> active_;
  std::vector<Entry> dismissed_;
  base::WeakPtrFactory<AnttpWritePrompter> weak_factory_{this};
};

// What to tell the user when their choice couldn't be saved.
std::u16string GetWriteErrorText(const AdminError& error);

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_BROWSER_ANTTP_WRITE_PROMPTER_H_
