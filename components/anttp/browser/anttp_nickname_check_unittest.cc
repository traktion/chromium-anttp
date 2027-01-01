// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/anttp_nickname_check.h"

#include <string>
#include <vector>

#include "testing/gtest/include/gtest/gtest.h"

namespace anttp {
namespace {

Contact ContactWithNickname(std::string identity,
                            std::optional<std::string> nickname) {
  Contact c;
  c.identity = std::move(identity);
  c.nickname = std::move(nickname);
  return c;
}

TEST(AnttpNicknameCheckTest, ExactCaseAndWhitespaceMatches) {
  std::vector<Contact> contacts = {
      ContactWithNickname("id1", "Alice Smith"),
      ContactWithNickname("id2", std::nullopt),
  };

  auto matches = FindSimilarNicknames("  alice   SMITH ", contacts);
  ASSERT_EQ(1u, matches.size());
  EXPECT_EQ("id1", matches[0].identity);
  EXPECT_EQ("Alice Smith", matches[0].nickname);
  EXPECT_TRUE(matches[0].is_exact);
}

TEST(AnttpNicknameCheckTest, ConfusableLookalikesMatch) {
  std::vector<Contact> contacts = {
      ContactWithNickname("id-alice", "Alice"),
      ContactWithNickname("id-mark", "mark"),
  };

  // Cyrillic 'А' (U+0410) in place of Latin 'A'.
  auto cyrillic = FindSimilarNicknames("\xD0\x90lice", contacts);
  ASSERT_EQ(1u, cyrillic.size());
  EXPECT_EQ("id-alice", cyrillic[0].identity);
  EXPECT_FALSE(cyrillic[0].is_exact);

  // '1' in place of 'l'.
  auto digit = FindSimilarNicknames("A1ice", contacts);
  ASSERT_EQ(1u, digit.size());
  EXPECT_EQ("id-alice", digit[0].identity);
  EXPECT_FALSE(digit[0].is_exact);

  // Diacritic variant 'Álice'.
  auto accented = FindSimilarNicknames("\xC3\x81lice", contacts);
  ASSERT_EQ(1u, accented.size());
  EXPECT_EQ("id-alice", accented[0].identity);
  EXPECT_FALSE(accented[0].is_exact);

  // Invisible zero-width space U+200B inside nickname.
  auto invisible = FindSimilarNicknames("Ali\xE2\x80\x8B" "ce", contacts);
  ASSERT_EQ(1u, invisible.size());
  EXPECT_EQ("id-alice", invisible[0].identity);

  // 'rn' lookalike for 'm'.
  auto rn = FindSimilarNicknames("rnark", contacts);
  ASSERT_EQ(1u, rn.size());
  EXPECT_EQ("id-mark", rn[0].identity);
  EXPECT_FALSE(rn[0].is_exact);
}

TEST(AnttpNicknameCheckTest, ExcludesSelfAndIgnoresDistinctNames) {
  std::vector<Contact> contacts = {
      ContactWithNickname("aaaa", "Alice"),
      ContactWithNickname("bbbb", "Bob"),
  };

  EXPECT_TRUE(FindSimilarNicknames("Alice", contacts, "AAAA").empty());
  EXPECT_TRUE(FindSimilarNicknames("Charlie", contacts).empty());
  EXPECT_TRUE(FindSimilarNicknames("   ", contacts).empty());
}

}  // namespace
}  // namespace anttp
