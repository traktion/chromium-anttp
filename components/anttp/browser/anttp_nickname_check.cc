// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/anttp/browser/anttp_nickname_check.h"

#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/strings/string_util.h"
#include "third_party/icu/source/common/unicode/normalizer2.h"
#include "third_party/icu/source/common/unicode/uchar.h"
#include "third_party/icu/source/common/unicode/unistr.h"
#include "third_party/icu/source/i18n/unicode/uspoof.h"

namespace anttp {

namespace {

// Matches AntTP's `is_deceptive`: control, invisible, and bidi override chars.
bool IsDeceptive(UChar32 c) {
  if (u_iscntrl(c)) {
    return true;
  }
  return c == 0x00AD || c == 0x061C || (c >= 0x200B && c <= 0x200F) ||
         (c >= 0x2028 && c <= 0x202E) || (c >= 0x2060 && c <= 0x206F) ||
         c == 0xFEFF;
}

// Strips deceptive characters, collapses whitespace runs to a single space,
// trims leading/trailing spaces, and case-folds.
icu::UnicodeString NormalizeNickname(std::string_view input) {
  icu::UnicodeString source =
      icu::UnicodeString::fromUTF8(icu::StringPiece(input.data(), input.size()));
  icu::UnicodeString cleaned;
  bool pending_space = false;
  for (int32_t i = 0; i < source.length();) {
    UChar32 c = source.char32At(i);
    i += U16_LENGTH(c);
    if (IsDeceptive(c)) {
      continue;
    }
    if (u_isUWhiteSpace(c)) {
      if (!cleaned.isEmpty()) {
        pending_space = true;
      }
      continue;
    }
    if (pending_space) {
      cleaned.append(static_cast<UChar32>(' '));
      pending_space = false;
    }
    cleaned.append(c);
  }
  cleaned.foldCase();
  return cleaned;
}

// Strips combining non-spacing marks after NFD decomposition so accented
// variants (e.g. "Álice" vs "Alice") map to the same skeleton.
icu::UnicodeString StripDiacritics(const icu::UnicodeString& input) {
  UErrorCode status = U_ZERO_ERROR;
  const icu::Normalizer2* nfd = icu::Normalizer2::getNFDInstance(status);
  if (U_FAILURE(status) || !nfd) {
    return input;
  }
  icu::UnicodeString decomposed = nfd->normalize(input, status);
  if (U_FAILURE(status)) {
    return input;
  }
  icu::UnicodeString out;
  for (int32_t i = 0; i < decomposed.length();) {
    UChar32 c = decomposed.char32At(i);
    i += U16_LENGTH(c);
    if (u_charType(c) != U_NON_SPACING_MARK) {
      out.append(c);
    }
  }
  return out;
}

struct SpoofCheckerHolder {
  SpoofCheckerHolder() {
    UErrorCode status = U_ZERO_ERROR;
    checker = uspoof_open(&status);
    if (U_FAILURE(status)) {
      checker = nullptr;
    }
  }
  ~SpoofCheckerHolder() {
    if (checker) {
      uspoof_close(checker.ExtractAsDangling());
    }
  }

  raw_ptr<USpoofChecker> checker = nullptr;
};

const USpoofChecker* GetSpoofChecker() {
  static base::NoDestructor<SpoofCheckerHolder> holder;
  return holder->checker;
}

// Computes a confusable skeleton for a normalized nickname.
icu::UnicodeString ComputeSkeleton(const icu::UnicodeString& normalized) {
  icu::UnicodeString base = StripDiacritics(normalized);
  const USpoofChecker* checker = GetSpoofChecker();
  if (!checker) {
    return base;
  }
  UErrorCode status = U_ZERO_ERROR;
  icu::UnicodeString skeleton;
  uspoof_getSkeletonUnicodeString(checker, 0, base, skeleton, &status);
  if (U_FAILURE(status)) {
    return base;
  }
  return StripDiacritics(skeleton);
}

}  // namespace

std::vector<SimilarContact> FindSimilarNicknames(
    std::string_view candidate,
    const std::vector<Contact>& contacts,
    std::string_view exclude_identity) {
  icu::UnicodeString candidate_norm = NormalizeNickname(candidate);
  if (candidate_norm.isEmpty()) {
    return {};
  }
  icu::UnicodeString candidate_skeleton = ComputeSkeleton(candidate_norm);
  const std::string excluded = base::ToLowerASCII(exclude_identity);

  std::vector<SimilarContact> matches;
  for (const Contact& contact : contacts) {
    if (!contact.nickname || contact.nickname->empty()) {
      continue;
    }
    if (!excluded.empty() && base::ToLowerASCII(contact.identity) == excluded) {
      continue;
    }
    icu::UnicodeString existing_norm = NormalizeNickname(*contact.nickname);
    if (existing_norm.isEmpty()) {
      continue;
    }
    if (candidate_norm == existing_norm) {
      matches.push_back(
          SimilarContact{contact.identity, *contact.nickname, /*is_exact=*/true});
      continue;
    }
    if (candidate_skeleton == ComputeSkeleton(existing_norm)) {
      matches.push_back(SimilarContact{contact.identity, *contact.nickname,
                                       /*is_exact=*/false});
    }
  }
  return matches;
}

}  // namespace anttp
