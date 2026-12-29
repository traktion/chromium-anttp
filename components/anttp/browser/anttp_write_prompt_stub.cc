// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/notreached.h"
#include "components/anttp/browser/anttp_write_prompt.h"

namespace anttp {

bool CanShowWritePrompt() {
  return false;
}

void ShowWritePrompt(content::WebContents* web_contents,
                     const url::Origin& app,
                     bool is_shared,
                     base::OnceCallback<void(WriteChoice)> callback) {
  NOTREACHED();
}

void ShowWriteError(content::WebContents* web_contents,
                    const url::Origin& app,
                    const std::u16string& reason) {
  NOTREACHED();
}

}  // namespace anttp
