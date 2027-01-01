// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ANTTP_BROWSER_ANTTP_NICKNAME_CHECK_H_
#define COMPONENTS_ANTTP_BROWSER_ANTTP_NICKNAME_CHECK_H_

#include <string>
#include <string_view>
#include <vector>

#include "components/anttp/browser/anttp_admin.h"

namespace anttp {

// A contact whose nickname is the same as, or visually confusable with, a
// candidate nickname.
struct SimilarContact {
  std::string identity;
  std::string nickname;
  // True when the trimmed, case-folded nicknames are identical; false when
  // they are visually confusable (e.g. homoglyphs or diacritic differences).
  bool is_exact = false;
};

// Returns every contact in `contacts` (excluding `exclude_identity`, compared
// case-insensitively) whose nickname is identical to or visually confusable
// with `candidate`.
std::vector<SimilarContact> FindSimilarNicknames(
    std::string_view candidate,
    const std::vector<Contact>& contacts,
    std::string_view exclude_identity = {});

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_BROWSER_ANTTP_NICKNAME_CHECK_H_
