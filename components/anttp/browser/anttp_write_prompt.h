// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ANTTP_BROWSER_ANTTP_WRITE_PROMPT_H_
#define COMPONENTS_ANTTP_BROWSER_ANTTP_WRITE_PROMPT_H_

#include <string>

#include "base/functional/callback.h"
#include "url/origin.h"

namespace content {
class WebContents;
}  // namespace content

namespace anttp {

inline constexpr char kWritePromptName[] = "AnttpWritePrompt";
inline constexpr char kWriteErrorName[] = "AnttpWriteError";

enum class WriteChoice {
  // The user closed it without choosing.
  kDismissed,
  // It went away without the user closing it, e.g. with its page or tab.
  kClosed,
  kAllowAlways,
  kAllowForLimitedTime,
  kBlock,
};

// False where there is no dialog yet (Android).
bool CanShowWritePrompt();

// Asks whether `app` may write, in a dialog on the tab. `callback` always runs
// once. Many apps share one origin if `is_shared`, so it can't be allowed for
// good.
void ShowWritePrompt(content::WebContents* web_contents,
                     const url::Origin& app,
                     bool is_shared,
                     base::OnceCallback<void(WriteChoice)> callback);

// Says that the user's choice couldn't be saved, and why.
void ShowWriteError(content::WebContents* web_contents,
                    const url::Origin& app,
                    const std::u16string& reason);

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_BROWSER_ANTTP_WRITE_PROMPT_H_
