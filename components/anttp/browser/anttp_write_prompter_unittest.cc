// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/anttp_write_prompter.h"

#include "testing/gtest/include/gtest/gtest.h"

// When to ask is covered by anttp_write_prompt_browsertest.cc.

namespace anttp {
namespace {

TEST(AnttpWriteErrorTextTest, SaysWhatWentWrong) {
  using Kind = AdminError::Kind;
  EXPECT_TRUE(GetWriteErrorText({Kind::kUnavailable, ""})
                  .starts_with(u"AntTP didn't answer."));
  EXPECT_TRUE(GetWriteErrorText({Kind::kUnauthorized, "wrong token"})
                  .starts_with(u"AntTP didn't accept"));
  EXPECT_EQ(u"AntTP's reason: leads nowhere",
            GetWriteErrorText({Kind::kRejected, "leads nowhere"}));
  // It did answer, so don't say that it isn't running.
  EXPECT_EQ(u"AntTP couldn't save it.",
            GetWriteErrorText({Kind::kRejected, ""}));
}

}  // namespace
}  // namespace anttp
